// SPDX-License-Identifier: GPL-3.0-or-later

#include "network/eth_network_manager.hpp"

#if defined(SHIELD_V5)

#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_eth.h>
#include <esp_eth_mac_w5500.h>
#include <esp_eth_phy_w5500.h>
#include <esp_event.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mdns.h>

#include <cstdio>
#include <cstring>

#include "app/app_limits.hpp"
#include "config/config_manager.hpp"
#include "network/detail/wifi.hpp"
#include "system/logger.hpp"

namespace {

constexpr const char* kTag = "EthNetwork";

// USR-ES1 / W5500 on the eBUS Adapter Shield v5, cf. adapter.ebusd.eu/v5.
// Pins come from the shieldv5_base build flags in platformio.ini.
#ifndef W5500_MISO
#define W5500_MISO 0
#endif
#ifndef W5500_MOSI
#define W5500_MOSI 2
#endif
#ifndef W5500_SCLK
#define W5500_SCLK 3
#endif
#ifndef W5500_CS
#define W5500_CS 6
#endif
#ifndef W5500_INT
#define W5500_INT 5
#endif
#ifndef W5500_RST
#define W5500_RST 1
#endif
#ifndef W5500_PWR_EN
#define W5500_PWR_EN 8
#endif

}  // namespace

ConfigManager* EthNetworkManager::config_manager_ = nullptr;
esp_ip4_addr_t EthNetworkManager::ip_address_{};
esp_ip4_addr_t EthNetworkManager::gateway_{};
esp_ip4_addr_t EthNetworkManager::netmask_{};
esp_ip4_addr_t EthNetworkManager::dns1_{};
esp_ip4_addr_t EthNetworkManager::dns2_{};
uint32_t EthNetworkManager::last_connect_ = 0;
int EthNetworkManager::reconnect_count_ = 0;
bool EthNetworkManager::link_up_ = false;
TaskHandle_t EthNetworkManager::status_led_task_handle_ = nullptr;
volatile EthNetworkManager::StatusLedMode EthNetworkManager::status_led_mode_ =
    EthNetworkManager::StatusLedMode::slow_blink;
int EthNetworkManager::status_led_pin_ = -1;
void (*EthNetworkManager::ip_assigned_callback_)(const std::string&) = nullptr;
esp_netif_t* EthNetworkManager::eth_netif_ = nullptr;
std::string EthNetworkManager::hostname_;

void EthNetworkManager::begin(ConfigManager* config_manager) {
  config_manager_ = config_manager;

  // Power the W5500 module: the shield feeds it from GPIO8 (3.3V rail of the
  // module, cf. the v5 documentation). Drive it high before any SPI access.
  {
    gpio_config_t pwr{};
    pwr.pin_bit_mask = 1ULL << W5500_PWR_EN;
    pwr.mode = GPIO_MODE_OUTPUT;
    pwr.pull_down_en = GPIO_PULLDOWN_DISABLE;
    pwr.pull_up_en = GPIO_PULLUP_DISABLE;
    pwr.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&pwr);
    gpio_set_level(static_cast<gpio_num_t>(W5500_PWR_EN), 1);
  }

  esp_err_t err = esp_netif_init();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    logger.error("esp_netif_init failed");
    return;
  }
  err = esp_event_loop_create_default();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    logger.error("esp_event_loop_create_default failed");
    return;
  }

  hostname_ = network::detail::wifi::buildHostname(
      config_manager_ != nullptr
          ? std::string(config_manager_->readString("thingName", "esp-eBus"))
          : std::string("esp-eBus"),
      "esp-eBus");

  // SPI2 (GPSPI2) bus for the W5500; any C3 GPIO routes through the matrix.
  spi_bus_config_t buscfg{};
  buscfg.mosi_io_num = W5500_MOSI;
  buscfg.miso_io_num = W5500_MISO;
  buscfg.sclk_io_num = W5500_SCLK;
  buscfg.quadwp_io_num = -1;
  buscfg.quadhd_io_num = -1;
  err = spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    logger.error("spi_bus_initialize failed");
    return;
  }

  spi_device_interface_config_t devcfg{};
  devcfg.command_bits = 16;  // W5500 frame: 16-bit address phase
  devcfg.address_bits = 8;   // + 8-bit control phase
  devcfg.mode = 0;
  devcfg.clock_speed_hz = 20 * 1000 * 1000;
  devcfg.queue_size = 20;
  devcfg.spics_io_num = W5500_CS;

  // The WIZnet driver adds the SPI device itself from this config.
  eth_w5500_config_t w5500_config =
      ETH_W5500_DEFAULT_CONFIG(SPI2_HOST, &devcfg);
  w5500_config.base.int_gpio_num = W5500_INT;
  w5500_config.base.poll_period_ms = 0;  // interrupt driven; INTN wired

  eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
  eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
  phy_config.reset_gpio_num = W5500_RST;

  esp_eth_mac_t* mac = esp_eth_mac_new_w5500(&w5500_config, &mac_config);
  esp_eth_phy_t* phy = esp_eth_phy_new_w5500(&phy_config);
  if (mac == nullptr || phy == nullptr) {
    logger.error("esp_eth_mac/phy_new_w5500 failed");
    return;
  }

  // The WIZnet driver only attaches its INT handler (gpio_isr_handler_add)
  // and relies on the app to install the GPIO ISR service first. Without it
  // the handler silently fails to register: the link timer still reports
  // link up, but RX interrupts never fire and incoming frames (DHCP
  // replies, ...) are dropped. Same flags as the eBUS library
  // (bus_esp.cpp, timing-critical RX input) so both share the service.
  err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL3);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    logger.error("gpio_install_isr_service failed");
    return;
  }

  // The W5500 has no EEPROM: without an explicit address its MAC stays
  // all-zero and DHCP/ARP silently fail. Use the chip eFuse MAC (same one
  // reported by macAddress() in the status API).
  uint8_t efuse_mac[6];
  if (esp_efuse_mac_get_default(efuse_mac) != ESP_OK ||
      mac->set_addr(mac, efuse_mac) != ESP_OK) {
    logger.error("Failed to set W5500 MAC address");
    return;
  }

  esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(mac, phy);
  esp_eth_handle_t eth_handle = nullptr;
  if (esp_eth_driver_install(&eth_config, &eth_handle) != ESP_OK) {
    logger.error("esp_eth_driver_install failed");
    return;
  }

  if (eth_netif_ == nullptr) {
    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    eth_netif_ = esp_netif_new(&netif_cfg);
  }
  if (eth_netif_ == nullptr) {
    logger.error("esp_netif_new failed");
    return;
  }

  err = esp_netif_set_hostname(eth_netif_, hostname_.c_str());
  if (err != ESP_OK) {
    logger.warn("esp_netif_set_hostname failed");
  }

  esp_event_handler_instance_register(ETH_EVENT, ESP_EVENT_ANY_ID,
                                      &EthNetworkManager::handleEvent, nullptr,
                                      nullptr);
  esp_event_handler_instance_register(IP_EVENT, IP_EVENT_ETH_GOT_IP,
                                      &EthNetworkManager::handleEvent, nullptr,
                                      nullptr);

  esp_eth_netif_glue_handle_t glue = esp_eth_new_netif_glue(eth_handle);
  if (glue == nullptr) {
    logger.error("esp_eth_new_netif_glue failed");
    return;
  }
  if (esp_netif_attach(eth_netif_, glue) != ESP_OK) {
    logger.error("esp_netif_attach failed");
    return;
  }

  // Static IP must be applied before the link comes up, otherwise DHCP
  // already negotiated a lease. Same NVS keys as the WiFi manager.
  applyStaticIpIfEnabled();

  if (esp_eth_start(eth_handle) != ESP_OK) {
    logger.error("esp_eth_start failed");
    return;
  }

  // mDNS (same services as the WiFi build: http.tcp on port 80)
  esp_err_t mdns_err = mdns_init();
  if (mdns_err != ESP_OK) {
    char buf[32];
    snprintf(buf, sizeof(buf), "mdns_init failed: %d", mdns_err);
    logger.warn(buf);
  } else {
    mdns_hostname_set(hostname_.c_str());
    mdns_instance_name_set(hostname_.c_str());
    mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
    logger.info("mDNS started: " + hostname_ + ".local");
  }

  logger.info("Ethernet started (W5500, SPI2)");
}

bool EthNetworkManager::isStaticIpEnabled() {
  return config_manager_ != nullptr &&
         config_manager_->readBool("staticIPEnabled");
}

std::string EthNetworkManager::getConfiguredIpAddress() {
  return config_manager_ != nullptr
             ? std::string(config_manager_->readString("ipAddress"))
             : "";
}

std::string EthNetworkManager::getConfiguredGateway() {
  return config_manager_ != nullptr
             ? std::string(config_manager_->readString("gateway"))
             : "";
}

std::string EthNetworkManager::getConfiguredNetmask() {
  return config_manager_ != nullptr
             ? std::string(config_manager_->readString("netmask"))
             : "";
}

std::string EthNetworkManager::getConfiguredDns1() {
  return config_manager_ != nullptr
             ? std::string(config_manager_->readString("dns1"))
             : "";
}

std::string EthNetworkManager::getConfiguredDns2() {
  return config_manager_ != nullptr
             ? std::string(config_manager_->readString("dns2"))
             : "";
}

void EthNetworkManager::applyStaticIpIfEnabled() {
  if (!isStaticIpEnabled()) {
    logger.info("Static IP disabled, using DHCP");
    return;
  }

  if (esp_netif_str_to_ip4(getConfiguredIpAddress().c_str(), &ip_address_) !=
          ESP_OK ||
      esp_netif_str_to_ip4(getConfiguredNetmask().c_str(), &netmask_) !=
          ESP_OK) {
    logger.warn("Invalid static IP/netmask config, falling back to DHCP");
    return;
  }

  const std::string gateway_value = getConfiguredGateway();
  gateway_.addr = 0;
  if (!gateway_value.empty() &&
      esp_netif_str_to_ip4(gateway_value.c_str(), &gateway_) != ESP_OK) {
    logger.warn("Invalid gateway configured, using 0.0.0.0");
    gateway_.addr = ESP_IP4TOADDR(0, 0, 0, 0);
  }

  if (esp_netif_dhcpc_stop(eth_netif_) != ESP_OK) {
    logger.warn("dhcpc_stop failed (may already be stopped)");
  }

  esp_netif_ip_info_t info{};
  info.ip = ip_address_;
  info.gw = gateway_;
  info.netmask = netmask_;
  if (esp_netif_set_ip_info(eth_netif_, &info) != ESP_OK) {
    logger.error("Failed to set static IP info");
    return;
  }

  for (int i = 0; i < 2; ++i) {
    const std::string dns_value = i == 0 ? getConfiguredDns1()
                                         : getConfiguredDns2();
    if (dns_value.empty()) continue;
    esp_ip4_addr_t dns{};
    if (esp_netif_str_to_ip4(dns_value.c_str(), &dns) != ESP_OK) {
      logger.warn(i == 0 ? "Invalid DNS1 configured, ignoring"
                         : "Invalid DNS2 configured, ignoring");
      continue;
    }
    esp_netif_dns_info_t dns_info{};
    dns_info.ip.u_addr.ip4 = dns;
    dns_info.ip.type = ESP_IPADDR_TYPE_V4;
    esp_netif_set_dns_info(eth_netif_,
                           i == 0 ? ESP_NETIF_DNS_MAIN
                                  : ESP_NETIF_DNS_BACKUP,
                           &dns_info);
    if (i == 0) dns1_ = dns;
    if (i == 1) dns2_ = dns;
  }

  char buf[128];
  snprintf(buf, sizeof(buf), "Static IP configured: %s, Gateway: %s",
           ipToString(ip_address_).data(), ipToString(gateway_).data());
  logger.info(buf);
}

void EthNetworkManager::handleEvent(void* arg, esp_event_base_t event_base,
                                    int32_t event_id, void* event_data) {
  (void)arg;
  if (event_base == ETH_EVENT) {
    switch (event_id) {
      case ETHERNET_EVENT_CONNECTED:
        if (!link_up_) {
          link_up_ = true;
          last_connect_ = static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
          logger.info("Ethernet link up");
        }
        setStatusLedMode(StatusLedMode::solid_on);
        break;
      case ETHERNET_EVENT_DISCONNECTED:
        if (link_up_) {
          link_up_ = false;
          ++reconnect_count_;
          logger.warn("Ethernet link down");
        }
        setStatusLedMode(StatusLedMode::slow_blink);
        break;
      case ETHERNET_EVENT_START:
        logger.info("Ethernet driver started");
        break;
      case ETHERNET_EVENT_STOP:
        logger.warn("Ethernet driver stopped");
        break;
      default:
        break;
    }
    return;
  }

  if (event_base == IP_EVENT && event_id == IP_EVENT_ETH_GOT_IP) {
    auto* event = static_cast<ip_event_got_ip_t*>(event_data);
    ip_address_ = event->ip_info.ip;
    gateway_ = event->ip_info.gw;
    netmask_ = event->ip_info.netmask;
    link_up_ = true;
    last_connect_ = static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    setStatusLedMode(StatusLedMode::solid_on);
    char buf[64];
    snprintf(buf, sizeof(buf), "Ethernet IP: %s",
             ipToString(ip_address_).data());
    logger.info(buf);
    if (ip_assigned_callback_ != nullptr) {
      ip_assigned_callback_(std::string(ipToString(ip_address_)));
    }
  }
}

uint32_t EthNetworkManager::getLastConnect() { return last_connect_; }

int EthNetworkManager::getReconnectCount() { return reconnect_count_; }

bool EthNetworkManager::isStaConnected() { return link_up_; }

std::string_view EthNetworkManager::getIpAddress() {
  return ipToString(ip_address_);
}

void EthNetworkManager::setStaIpAssignedCallback(
    void (*callback)(const std::string& ip_address)) {
  ip_assigned_callback_ = callback;
}

bool EthNetworkManager::getStaIpInfo(esp_netif_ip_info_t* out_info) {
  if (out_info == nullptr || eth_netif_ == nullptr) return false;
  return esp_netif_get_ip_info(eth_netif_, out_info) == ESP_OK;
}

bool EthNetworkManager::getDnsIp(uint8_t index, esp_ip4_addr_t* out_ip) {
  if (out_ip == nullptr || eth_netif_ == nullptr || index > 1) return false;
  esp_netif_dns_info_t dns{};
  const esp_netif_dns_type_t type =
      index == 0 ? ESP_NETIF_DNS_MAIN : ESP_NETIF_DNS_BACKUP;
  if (esp_netif_get_dns_info(eth_netif_, type, &dns) != ESP_OK) return false;
  if (dns.ip.type != ESP_IPADDR_TYPE_V4) return false;
  *out_ip = dns.ip.u_addr.ip4;
  return true;
}

std::string_view EthNetworkManager::ipToString(const esp_ip4_addr_t& ip) {
  static char buf[16];
  snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ip));
  return buf;
}

int32_t EthNetworkManager::rssi() { return 0; }

std::string_view EthNetworkManager::ssid() { return "eth"; }

std::string_view EthNetworkManager::bssidStr() {
  return "00:00:00:00:00:00";
}

int32_t EthNetworkManager::channel() { return 0; }

const char* EthNetworkManager::getHostname() { return hostname_.c_str(); }

std::string_view EthNetworkManager::macAddress() {
  thread_local static char buffer[18]{};
  uint8_t mac[6]{};
  if (esp_efuse_mac_get_default(mac) != ESP_OK) return {};
  std::snprintf(buffer, sizeof(buffer), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0],
                mac[1], mac[2], mac[3], mac[4], mac[5]);
  return buffer;
}

void EthNetworkManager::setStatusLedPin(int pin) {
  status_led_pin_ = pin;
  initStatusLed();
}

void EthNetworkManager::statusLedTaskEntry(void* arg) {
  (void)arg;
  statusLedTaskLoop();
}

void EthNetworkManager::statusLedTaskLoop() {
  bool led_on = false;
  while (true) {
    if (status_led_pin_ < 0) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }

    if (status_led_mode_ == StatusLedMode::solid_on) {
      gpio_set_level(static_cast<gpio_num_t>(status_led_pin_), 1);
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }

    led_on = !led_on;
    gpio_set_level(static_cast<gpio_num_t>(status_led_pin_), led_on ? 1 : 0);
    vTaskDelay(pdMS_TO_TICKS(700));
  }
}

void EthNetworkManager::initStatusLed() {
  if (status_led_pin_ < 0) {
    return;
  }

  gpio_config_t config{};
  config.pin_bit_mask = 1ULL << status_led_pin_;
  config.mode = GPIO_MODE_OUTPUT;
  config.pull_down_en = GPIO_PULLDOWN_DISABLE;
  config.pull_up_en = GPIO_PULLUP_DISABLE;
  config.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&config);
  gpio_set_level(static_cast<gpio_num_t>(status_led_pin_), 0);
  if (status_led_task_handle_ == nullptr) {
    xTaskCreate(statusLedTaskEntry, "status_led",
                app::limits::Task::status_led_stack, nullptr,
                app::limits::Task::status_led_priority,
                &status_led_task_handle_);
  }
}

void EthNetworkManager::setStatusLedMode(StatusLedMode mode) {
  status_led_mode_ = mode;
}

TaskHandle_t EthNetworkManager::getStatusLedTaskHandle() {
  return status_led_task_handle_;
}

void EthNetworkManager::logEthernetSlice() {
  // One-shot diagnostics after repeated link failures; kept minimal on
  // Ethernet where there is no SSID/password to expose.
  char buf[96];
  snprintf(buf, sizeof(buf),
           "Ethernet diag: link=%d ip=%s mac=%s", link_up_ ? 1 : 0,
           ipToString(ip_address_).data(), macAddress().data());
  logger.warn(buf);
}

void appendWifiStatus(ebus::detail::JsonWriter& writer) {
  writer.writeField("last_connect", EthNetworkManager::getLastConnect());
  writer.writeField("reconnect_count",
                    EthNetworkManager::getReconnectCount());
  writer.writeField("rssi", EthNetworkManager::rssi());
  if (EthNetworkManager::isStaticIpEnabled()) {
    writer.writeField("static_ip", true);
    writer.writeField("ip_address",
                      EthNetworkManager::getConfiguredIpAddress());
    writer.writeField("gateway", EthNetworkManager::getConfiguredGateway());
    writer.writeField("netmask", EthNetworkManager::getConfiguredNetmask());
    writer.writeField("dns1", EthNetworkManager::getConfiguredDns1());
    writer.writeField("dns2", EthNetworkManager::getConfiguredDns2());
  } else {
    esp_netif_ip_info_t eth_ip_info{};
    const bool has_ip = EthNetworkManager::getStaIpInfo(&eth_ip_info);
    esp_ip4_addr_t dns_main{}, dns_backup{};
    const bool has_dns_main = EthNetworkManager::getDnsIp(0, &dns_main);
    const bool has_dns_backup = EthNetworkManager::getDnsIp(1, &dns_backup);
    writer.writeField("static_ip", false);
    writer.writeField(
        "ip_address",
        has_ip ? EthNetworkManager::ipToString(eth_ip_info.ip) : "");
    writer.writeField(
        "gateway",
        has_ip ? EthNetworkManager::ipToString(eth_ip_info.gw) : "");
    writer.writeField(
        "netmask",
        has_ip ? EthNetworkManager::ipToString(eth_ip_info.netmask) : "");
    writer.writeField(
        "dns1", has_dns_main ? EthNetworkManager::ipToString(dns_main) : "");
    writer.writeField(
        "dns2", has_dns_backup ? EthNetworkManager::ipToString(dns_backup)
                               : "");
  }
  writer.writeField("ssid", EthNetworkManager::ssid());
  writer.writeField("bssid", EthNetworkManager::bssidStr());
  writer.writeField("channel", EthNetworkManager::channel());
  writer.writeField("hostname", EthNetworkManager::getHostname());
  writer.writeField("mac_address", EthNetworkManager::macAddress());
}

#endif  // SHIELD_V5
