// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Minimal gpio mock for host tests: only what src/api/status_api.cpp uses
// in its health diagnostics (bus idle level under #ifdef UART_RX).

#include <cstdint>

using gpio_num_t = int;

inline int gpio_get_level(gpio_num_t /*pin*/) { return 1; }
