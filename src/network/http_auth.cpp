// SPDX-License-Identifier: GPL-3.0-or-later
#include "network/http_auth.hpp"

#include <mbedtls/base64.h>

#include <cstring>
#include <string>
#include <string_view>

#include "config/config_manager.hpp"
#include "network/network_manager.hpp"

namespace HttpAuth {

namespace {

void sendUnauthorized(httpd_req_t* req) {
  httpd_resp_set_status(req, "401 Unauthorized");
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_hdr(req, "WWW-Authenticate",
                     "Basic realm=\"esp-ebus\", charset=\"UTF-8\"");
  httpd_resp_send(req, "Unauthorized", HTTPD_RESP_USE_STRLEN);
}

}  // namespace

bool isEnabled() {
  std::string_view user = ConfigManager::readString("httpUser");
  std::string_view pass = ConfigManager::readString("httpPassword");
  return !user.empty() && !pass.empty();
}

bool isSetupMode() {
#if defined(SHIELD_V5)
  // Ethernet build: no WiFi AP fallback exists.
  return !NetworkManager::isStaConnected();
#else
  return !NetworkManager::isStaConnected() &&
         NetworkManager::getMode() != WIFI_MODE_STA;
#endif
}

bool checkRequest(httpd_req_t* req) {
  // Read once: NVS reads go through a shared static buffer.
  std::string user(ConfigManager::readString("httpUser"));
  std::string pass(ConfigManager::readString("httpPassword"));
  if (user.empty() || pass.empty() || isSetupMode()) return true;

  char header[160];
  if (httpd_req_get_hdr_value_str(req, "Authorization", header,
                                  sizeof(header)) != ESP_OK ||
      strncmp(header, "Basic ", 6) != 0) {
    sendUnauthorized(req);
    return false;
  }

  // Decode "Basic base64(user:pass)".
  unsigned char decoded[128];
  size_t decoded_len = 0;
  const char* src = header + 6;
  if (mbedtls_base64_decode(
          decoded, sizeof(decoded), &decoded_len,
          reinterpret_cast<const unsigned char*>(src), std::strlen(src)) != 0) {
    sendUnauthorized(req);
    return false;
  }

  std::string_view creds(reinterpret_cast<char*>(decoded), decoded_len);
  const size_t colon = creds.find(':');
  if (colon == std::string_view::npos) {
    sendUnauthorized(req);
    return false;
  }

  if (creds.substr(0, colon) == user && creds.substr(colon + 1) == pass) {
    return true;
  }

  sendUnauthorized(req);
  return false;
}

}  // namespace HttpAuth
