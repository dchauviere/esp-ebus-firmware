// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Single network facade for the application code. Shield v5 builds with
// Ethernet (SHIELD_V5) use the W5500 manager; all other builds use WiFi.
#if defined(SHIELD_V5)
#include "network/eth_network_manager.hpp"
using NetworkManager = EthNetworkManager;
#else
#include "network/wifi_network_manager.hpp"
using NetworkManager = WifiNetworkManager;
#endif
