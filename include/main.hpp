// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <ebus/types.hpp>
#include <string>

#include "hardware/uart_port.hpp"

// Early platform helpers (moved out of main.cpp)
#include "hardware/board_control.hpp"
#include "system/device_identity.hpp"

#define MAX_WIFI_CLIENTS 4

// eBUS UART pins (danman adapter defaults, overridden by build flags on
// other boards, e.g. eBUS Adapter Shield v5: TX=GPIO10, RX=GPIO7)
#ifndef UART_TX
#define UART_TX 20
#endif
#ifndef UART_RX
#define UART_RX 21
#endif
#if !defined(EBUS_INTERNAL)
#define USE_SOFTWARE_SERIAL 0
#define USE_ASYNCHRONOUS 0  // requires USE_SOFTWARE_SERIAL
#endif

namespace ebus::detail {
class JsonWriter;  // Forward declaration
}

inline int DEBUG_LOG(const char* format, ...) { return 0; }
int DEBUG_LOG_IMPL(const char* format, ...);
// #define DEBUG_LOG DEBUG_LOG_IMPL
