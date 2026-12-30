#pragma once

#include <cstdint>

#include "esp_err.h"

class WifiAp {
public:
    static esp_err_t start(const char* ssid, const char* password);
    static esp_err_t connectSta(const char* ssid, const char* password, uint32_t timeoutMs = 15000);
    static void disconnectSta();
};