#pragma once

// Put your local Wi-Fi/server credentials in device_config.local.h (gitignored).
// If no local file exists, this placeholder configuration still compiles but
// cannot connect until you copy and fill the values described in README.md.
#if __has_include("device_config.local.h")
  #include "device_config.local.h"
#else
  #define ATM_WIFI_SSID "YOUR_WIFI_SSID"
  #define ATM_WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
  #define ATM_API_BASE_URL "https://YOUR_PUBLIC_HOST"
  #define ATM_DEVICE_ID "atm-pune-01"
  #define ATM_DEVICE_API_TOKEN "REPLACE_WITH_DEVICE_API_TOKEN"
  static const char* ATM_SERVER_ROOT_CA = R"ATM_CA(-----BEGIN CERTIFICATE-----
PASTE_YOUR_SERVER_ROOT_CA_PEM_HERE
-----END CERTIFICATE-----)ATM_CA";
#endif
