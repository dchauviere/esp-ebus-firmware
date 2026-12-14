// SPDX-License-Identifier: GPL-3.0-or-later
#include "api/status_api.hpp"

#include "network/http.hpp"
#include "network/http_utils.hpp"

#if defined(EBUS_INTERNAL)
#include <esp_timer.h>

#include <driver/gpio.h>

#if __has_include("app/build_info_gen.hpp")
#include "app/build_info_gen.hpp"
#endif

#include "app/ebus_accessor.hpp"
#include "app/mqtt.hpp"
#include "config/app_config.hpp"
#include "network/network_manager.hpp"
#include "system/device_status.hpp"
#include "system/logger.hpp"
#endif

namespace {

// cppcheck-suppress syntaxError
extern const char status_html_start[] asm("_binary_status_html_start");

// Defined in the ebus lib (bus_esp.cpp). See the UartDiag block there.
// Weak: builds resolving ebus-lib via the lib_deps pin (a revision without
// the diagnostics) leave it undefined; the health handler checks for null.
extern "C" __attribute__((weak)) void ebus_uart_diag_snapshot(
    uint32_t out[16]);

}  // namespace

StatusApi::StatusApi() {}

bool StatusApi::registerHandlers(httpd_handle_t server) {
  if (server == nullptr) return false;

  registerUri("/status", HTTP_GET, handleStatusPage);
#if defined(EBUS_INTERNAL)
  registerUri("/api/v1/health", HTTP_GET, handleHealth);
#endif

  return true;
}

esp_err_t StatusApi::handleStatusPage(httpd_req_t* req) {
  HttpUtils::sendResponse(req, "200 OK", "text/html", status_html_start);
  return ESP_OK;
}

#if defined(EBUS_INTERNAL)

esp_err_t StatusApi::handleHealth(httpd_req_t* req) {
  HttpUtils::ChunkedResponse response(req);
  httpd_resp_set_type(req, "application/json;charset=utf-8");
  HttpUtils::applyCustomHeaders(req);
  ebus::detail::JsonWriter writer(
      [&response](std::string_view chunk) { response.write(chunk); });

  uint32_t total_messages = 0;
  uint32_t total_errors = 0;
  float error_rate = 0.0f;
  bool breaker_open = false;

  getEbusController().fetchMetrics([&](const ebus::Metrics& m) {
    total_messages = m.handler.messages_passive + m.handler.messages_active +
                     m.handler.messages_reactive;
    total_errors = m.handler.error_passive + m.handler.error_reactive +
                   m.handler.error_active;
    error_rate = m.handler.errorRate();
    breaker_open = m.scheduler.breaker_open;
  });

  {
    auto scope = writer.objectScope();
#if __has_include("app/build_info_gen.hpp")
    writer.writeField("firmware", AUTO_VERSION);
    writer.writeField("build", build_time_str);
#else
    writer.writeField("firmware", AUTO_VERSION);
    writer.writeField("build", __DATE__ " " __TIME__);
#endif
    writer.writeField("uptime",
                      static_cast<uint64_t>(esp_timer_get_time() / 1000ULL));
    writer.writeField("reset_code", DeviceStatus::resetCode());
    writer.writeField("rssi", NetworkManager::rssi());
    writer.writeField("wifi_reconnects",
                      NetworkManager::getReconnectCount());
    writer.writeField("mqtt_connected", DeviceStatus::mqtt().isConnected());
    writer.writeField("bus_write_enabled",
                      DeviceStatus::config().bus.write_enabled);
    // Raw RX pad diagnostic (UART inversion investigation, 2026-12-13):
    // idle level of the eBUS RX pin plus transition count over 20 ms
    // (~5 byte times at 2400 8N1). Busy-wait is acceptable here: the
    // handler runs on the HTTP server task, never on the bus thread.
    // UART_RX is only defined on boards that set it (shield v5 envs).
#ifdef UART_RX
    {
      const gpio_num_t rx_pin = static_cast<gpio_num_t>(UART_RX);
      const int idle = gpio_get_level(rx_pin);
      int transitions = 0;
      int previous = idle;
      const int64_t start_us = esp_timer_get_time();
      while (esp_timer_get_time() - start_us < 20000) {
        const int level = gpio_get_level(rx_pin);
        if (level != previous) {
          ++transitions;
          previous = level;
        }
      }
      writer.writeField("rx_pad_idle", idle);
      writer.writeField("rx_pad_transitions_20ms", transitions);
    }
#endif  // UART_RX
    // UART event counters from the ebus event runner (see bus_esp.cpp):
    // whether the driver sees events at all and which error path flushes
    // the input. Order: data, break, frame_err, ovf, buf_full, bytes_read,
    // recoveries, failed_tx, edge_isr, syn_stamp_ok, syn_stamp_fail,
    // recovering_skipped.
    {
      if (ebus_uart_diag_snapshot != nullptr) {
        uint32_t diag[16];
        ebus_uart_diag_snapshot(diag);
        static const char* const names[16] = {
            "uart_evt_data", "uart_evt_break", "uart_evt_frame_err",
            "uart_evt_ovf", "uart_evt_buf_full", "uart_bytes_read",
            "uart_recoveries", "uart_failed_tx", "uart_edge_isr",
            "uart_syn_stamp_ok", "uart_syn_stamp_fail",
            "uart_recovering_skipped", "uart_syn_d0_us", "uart_syn_d1_us",
            "uart_syn_d2_us", "uart_syn_age_us"};
        for (int i = 0; i < 16; ++i) writer.writeField(names[i], diag[i]);
      }
    }
    writer.writeField("error_rate_pct", error_rate);
    writer.writeField("breaker_open", breaker_open);
    writer.writeField("messages", total_messages);
    writer.writeField("errors", total_errors);
    {
      auto logger_scope = writer.objectScope("logger");
      writer.writeField("ring_overwrites", logger.getRingOverwriteCount());
      writer.writeField("print_drops", logger.getPrintDropCount());
    }
  }
  return response.finish();
}

#endif
