#pragma once

#include <atomic>

#include "esp_err.h"

class CalibrationStore {
public:
    static constexpr int DEFAULT_BASELINE_MV = 650;
    static constexpr int MIN_VALID_MV = 100;
    static constexpr int MAX_VALID_MV = 4500;

    esp_err_t load();
    esp_err_t saveBaselineMv(int baselineMv);

    int getBaselineMv() const { return baselineMv_.load(); }
    bool isSaved() const { return saved_.load(); }

private:
    std::atomic<int> baselineMv_{DEFAULT_BASELINE_MV};
    std::atomic<bool> saved_{false};
};