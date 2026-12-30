#pragma once

#include "esp_err.h"

class WifiAp {
public:
    static esp_err_t start(const char* ssid, const char* password);
};