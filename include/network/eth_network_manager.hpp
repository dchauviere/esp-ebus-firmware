// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Ethernet network manager for the eBUS Adapter Shield v5 with the USR-ES1
// (W5500) module, cf. adapter.ebusd.eu/v5 (I/O table, "Ethernet" column):
// MISO=GPIO0, RST=GPIO1, MOSI=GPIO2, SCLK=GPIO3, INTN=GPIO5, CS=GPIO6,
// module power = GPIO8 (driven high before the driver starts).
// Mirrors the WifiNetworkManager static API so callers can go through the
// NetworkManager facade (network/network_manager.hpp) without branching.

#if defined(SHIELD_V5)

#include <esp_netif_types.h>

#include <ebus/detail/json_writer.hpp>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string>
#include <string_view>

class ConfigManager;

class EthNetworkManager {
 public:
  EthNetworkManager() = delete;

  static void begin(ConfigManager* config_manager);

  static uint32_t getLastConnect();
  static int getReconnectCount();
  // True once the W5500 link is up and the netif has an address (DHCP or
  // static). Name kept identical to WifiNetworkManager for the facade.
  static bool isStaConnected();
  static std::string_view getIpAddress();
  static void setStaIpAssignedCallback(
      void (*callback)(const std::string& ip_address));
  static bool isStaticIpEnabled();

  // Same NVS keys as the WiFi manager: the web config page already edits
  // them, and on a Shield v5 build only one of the two managers runs.
  static std::string getConfiguredIpAddress();
  static std::string getConfiguredGateway();
  static std::string getConfiguredNetmask();
  static std::string getConfiguredDns1();
  static std::string getConfiguredDns2();

  static bool getStaIpInfo(esp_netif_ip_info_t* out_info);
  static bool getDnsIp(uint8_t index, esp_ip4_addr_t* out_ip);
  static std::string_view ipToString(const esp_ip4_addr_t& ip);

  static int32_t rssi();                // no WiFi: always 0
  static std::string_view ssid();       // no WiFi: constant "eth"
  static std::string_view bssidStr();   // no WiFi: all zeros
  static int32_t channel();             // no WiFi: always 0
  static const char* getHostname();
  static std::string_view macAddress();
  static void setStatusLedPin(int pin);

  static void handleEvent(void* arg, esp_event_base_t event_base,
                          int32_t event_id, void* event_data);

  static TaskHandle_t getStatusLedTaskHandle();

 private:
  enum class StatusLedMode : uint8_t { slow_blink = 0, solid_on = 1 };

  static void applyStaticIpIfEnabled();
  static void statusLedTaskEntry(void* arg);
  static void statusLedTaskLoop();
  static void initStatusLed();
  static void setStatusLedMode(StatusLedMode mode);
  static void logEthernetSlice();

  static ConfigManager* config_manager_;
  static esp_ip4_addr_t ip_address_;
  static esp_ip4_addr_t gateway_;
  static esp_ip4_addr_t netmask_;
  static esp_ip4_addr_t dns1_;
  static esp_ip4_addr_t dns2_;
  static uint32_t last_connect_;
  static int reconnect_count_;
  static bool link_up_;
  static TaskHandle_t status_led_task_handle_;
  static volatile StatusLedMode status_led_mode_;
  static int status_led_pin_;
  static void (*ip_assigned_callback_)(const std::string& ip_address);
  static esp_netif_t* eth_netif_;
  static std::string hostname_;
};

// Same role/shape as the WiFi build's appendWifiStatus (the "/api/v1/network"
// "wifi" section keeps its JSON keys; SSID/RSSI are constants on Ethernet).
void appendWifiStatus(ebus::detail::JsonWriter& writer);

#endif  // SHIELD_V5
