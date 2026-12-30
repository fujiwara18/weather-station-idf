#pragma once

#include <cstdint>

struct SensorData {
    float temperatureC = 0.0f;
    float humidityPct = 0.0f;
    float pressureHpa = 0.0f;
    bool hasPressure = false;
    bool envValid = false;

    int airQualityRaw = 0;
    int airQualityMv = 0;
    uint32_t uptimeSec = 0;
};