#pragma once
// Copy this file to secrets.h and fill it in. secrets.h is ignored by git.
const char* WIFI_SSID = "YOUR_WIFI";          // 2.4 GHz network (the ESP32 cannot join 5 GHz)
const char* WIFI_PASS = "YOUR_PASSWORD";
const char* AP_PASS = "CHANGE_ME_123";         // password of the board's own hotspot, 8+ characters, change it
const char* SMS_DEFAULT = "P|0=+201XXXXXXXXX|1=+201XXXXXXXXX";   // 0 = ground, 1 = first, A = house admin; used until the app sends its own numbers
const bool CALL_ON_SOS = false;               // true = also ring the first number for 25 s on an emergency
