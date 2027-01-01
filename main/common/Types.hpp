#pragma once

#include <cstdint>

enum class AirQualityLevel : uint8_t {
    Good = 0,
    Moderate,
    Poor,
    Bad
};

inline const char* airQualityLabel(AirQualityLevel level) {
    switch (level) {
        case AirQualityLevel::Good:     return "DOBRA";
        case AirQualityLevel::Moderate: return "SREDNIA";
        case AirQualityLevel::Poor:     return "SLABA";
        case AirQualityLevel::Bad:      return "ZLA";
    }
    return "BRAK";
}

inline int computeAirQualityPct(int sensorMv, int baselineMv, int worstMv = 3000) {
    if (sensorMv <= baselineMv) {
        return 100;
    }
    const int span = worstMv - baselineMv;
    if (span <= 0) {
        return 0;
    }
    const int delta = sensorMv - baselineMv;
    const int pollution = (delta * 100) / span;
    const int score = 100 - pollution;
    return (score < 0) ? 0 : score;
}

inline AirQualityLevel classifyAirQuality(int qualityPct) {
    if (qualityPct >= 80) {
        return AirQualityLevel::Good;
    }
    if (qualityPct >= 55) {
        return AirQualityLevel::Moderate;
    }
    if (qualityPct >= 30) {
        return AirQualityLevel::Poor;
    }
    return AirQualityLevel::Bad;
}

struct SensorData {
    float temperatureC = 0.0f;
    float humidityPct = 0.0f;
    float pressureHpa = 0.0f;
    bool hasPressure = false;
    bool envValid = false;

    // Diagnostyka / porownanie czujnikow (nie trafia do CSV ani Supabase)
    bool bmeValid = false;
    bool dhtValid = false;
    float dhtTemperatureC = 0.0f;
    float dhtHumidityPct = 0.0f;

    int airQualityRaw = 0;
    int airQualityMv = 0;
    int airQualityPct = 100;
    AirQualityLevel airQualityLevel = AirQualityLevel::Good;

    uint32_t uptimeSec = 0;
};