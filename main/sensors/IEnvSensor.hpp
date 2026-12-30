#pragma once

#include "esp_err.h"

struct EnvReading {
    float temperatureC = 0.0f;
    float humidityPct = 0.0f;
    float pressureHpa = 0.0f;
    bool hasPressure = false;
};

class IEnvSensor {
public:
    virtual ~IEnvSensor() = default;

    virtual esp_err_t init() = 0;
    virtual esp_err_t read(EnvReading& out) = 0;
    virtual const char* name() const = 0;
};