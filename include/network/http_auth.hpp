// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <esp_http_server.h>

// Basic auth gate for the web IHM and /api/v1/* endpoints.
//
// Credentials come from NVS keys "httpUser" / "httpPassword" (see
// ConfigManager). Auth is disabled while either is empty, which lets a
// fresh device be configured without credentials. In WiFi AP setup mode
// (no STA connection, AP interface up — same condition as the captive
// portal redirect in http.cpp) requests bypass auth so the initial
// configuration remains reachable.
namespace HttpAuth {

// True when both httpUser and httpPassword are set in NVS.
bool isEnabled();

// True in AP setup mode (captive portal condition, see http.cpp).
bool isSetupMode();

// Checks the request against Basic credentials. Returns true when the
// request may proceed (auth disabled, setup mode, or valid credentials).
// On failure, sends a 401 response and returns false.
bool checkRequest(httpd_req_t* req);

}  // namespace HttpAuth
