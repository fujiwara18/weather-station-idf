#pragma once

#include <array>
#include <cstddef>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "common/Types.hpp"

template <size_t Capacity>
class HistoryBuffer {
public:
    HistoryBuffer() = default;

    ~HistoryBuffer() {
        if (mutex_ != nullptr) {
            vSemaphoreDelete(mutex_);
            mutex_ = nullptr;
        }
    }

    HistoryBuffer(const HistoryBuffer&) = delete;
    HistoryBuffer& operator=(const HistoryBuffer&) = delete;

    bool init() {
        if (mutex_ == nullptr) {
            mutex_ = xSemaphoreCreateMutex();
        }
        return mutex_ != nullptr;
    }

    void push(const SensorData& sample) {
        if (mutex_ == nullptr || xSemaphoreTake(mutex_, portMAX_DELAY) != pdTRUE) {
            return;
        }
        items_[writeIdx_] = sample;
        writeIdx_ = (writeIdx_ + 1) % Capacity;
        if (count_ < Capacity) {
            ++count_;
        }
        xSemaphoreGive(mutex_);
    }

    size_t copySnapshot(SensorData* out, size_t maxItems) const {
        if (mutex_ == nullptr || out == nullptr || maxItems == 0) {
            return 0;
        }
        if (xSemaphoreTake(mutex_, portMAX_DELAY) != pdTRUE) {
            return 0;
        }

        const size_t n = (count_ < maxItems) ? count_ : maxItems;
        const size_t oldestIdx = (writeIdx_ + Capacity - count_) % Capacity;
        const size_t skip = count_ - n;

        for (size_t i = 0; i < n; ++i) {
            out[i] = items_[(oldestIdx + skip + i) % Capacity];
        }

        xSemaphoreGive(mutex_);
        return n;
    }

private:
    std::array<SensorData, Capacity> items_{};
    size_t writeIdx_ = 0;
    size_t count_ = 0;
    SemaphoreHandle_t mutex_ = nullptr;
};