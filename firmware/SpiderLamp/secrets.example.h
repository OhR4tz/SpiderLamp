#pragma once

// Copy this file to firmware/SpiderLamp/secrets.h and fill it in locally.
// Never commit secrets.h. Berkeley-IoT uses a per-device PSK, without a username.
#define WIFI_HOME_SSID ""
#define WIFI_HOME_PASSWORD ""
#define WIFI_BERKELEY_SSID "Berkeley-IoT"
#define WIFI_BERKELEY_PASSWORD ""

// Required to change effects or inject a test count through the local site/API.
// Use a long random string; leave blank to disable remote writes.
#define OPERATOR_TOKEN ""

// Optional device hotspot for LANs that isolate Wi-Fi clients (e.g. campus IoT).
// Phone joins this hotspot and opens http://192.168.4.1 while STA still streams.
#define CONTROL_AP_ENABLED false
#define CONTROL_AP_SSID "SpiderLamp-Control"
#define CONTROL_AP_PASSWORD ""
