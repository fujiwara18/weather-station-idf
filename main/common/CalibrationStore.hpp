#pragma once

#include <atomic>
#include <string>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

class CalibrationStore {
public:
    static constexpr int DEFAULT_BASELINE_MV = 328;
    static constexpr int MIN_VALID_MV = 100;
    static constexpr int MAX_VALID_MV = 4500;
    static constexpr const char* DEFAULT_LOCATION = "Pokój akademicki";

    ~CalibrationStore();

    esp_err_t load();
    esp_err_t saveBaselineMv(int baselineMv);
    esp_err_t saveLocation(const std::string& rawLocation);

    int getBaselineMv() const { return baselineMv_.load(); }
    bool isSaved() const { return saved_.load(); }
    std::string getLocation() const;

private:
    static std::string sanitizeLocation(const std::string& raw);

    std::atomic<int> baselineMv_{DEFAULT_BASELINE_MV};
    std::atomic<bool> saved_{false};
    std::string location_{DEFAULT_LOCATION};
    mutable SemaphoreHandle_t locMutex_ = nullptr;
};