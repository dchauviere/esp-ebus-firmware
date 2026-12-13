// SPDX-License-Identifier: GPL-3.0-or-later
#include "main.hpp"

#include <esp_rom_sys.h>
#include <freertos/task.h>

#if defined(EBUS_UART_INVERT) && defined(UART_TX)
#include <driver/gpio.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>

#include "app/app.hpp"
#include "config/config_manager.hpp"
#include "system/device_status.hpp"
#include "system/logger.hpp"

#if defined(EBUS_INTERNAL)
#include <ebus/controller.hpp>
#endif

ConfigManager config_manager;

extern "C" void app_main(void) {
#if defined(EBUS_UART_INVERT) && defined(UART_TX)
  // Boot fail-safe, software equivalent of the c6-iso R14 pull-down: hold the
  // TX pad low from the earliest point of the application until the UART
  // driver inverts it. Without it the pad floats during boot/OTA/crash
  // windows and the BC817 stage keeps the bus dominant, which faults the
  // heating system.
  constexpr gpio_num_t tx_pad = static_cast<gpio_num_t>(UART_TX);
  gpio_reset_pin(tx_pad);
  gpio_set_direction(tx_pad, GPIO_MODE_INPUT);
  gpio_pulldown_en(tx_pad);
#endif

  debug_ser.begin(115200);
  debug_ser.setDebugOutput(true);

  logger.info("Starting esp-ebus adapter version " AUTO_VERSION);

#if defined(EBUS_INTERNAL)
  // Connect library logger to app logger. Runs on the caller's task
  // (often the bus thread): no printf/snprintf here, prefix by hand.
  ebus::Controller::setLogSink([](ebus::LogLevel level, std::string_view msg) {
    char buf[max_msg_length];
    constexpr std::string_view prefix("eBUS-Lib: ");
    size_t n = std::min(msg.size(), sizeof(buf) - prefix.size() - 1);
    std::memcpy(buf, prefix.data(), prefix.size());
    std::memcpy(buf + prefix.size(), msg.data(), n);
    std::string_view out(buf, prefix.size() + n);

    switch (level) {
      case ebus::LogLevel::error:
        logger.error(out);
        break;
      case ebus::LogLevel::info:
        logger.info(out);
        break;
      case ebus::LogLevel::debug:
        logger.debug(out);
        break;
      default:
        break;
    }
  });
#endif

  DeviceStatus::setResetCode((uint32_t)esp_rom_get_reset_reason(0));

  App app(config_manager);
  if (!app.begin()) {
    logger.error("Application initialization failed, restarting");
    restart();
  }

  app.loop();
  vTaskDelete(nullptr);
}
