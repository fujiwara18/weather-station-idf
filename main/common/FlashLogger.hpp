#pragma once

#include <cstddef>
#include <string>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "common/Types.hpp"

struct FlashStats {
    size_t recordCount = 0;
    size_t usedBytes = 0;
    size_t totalBytes = 0;
};

class FlashLogger {
public:
    using ChunkWriter = bool (*)(const char* data, size_t len, void* ctx);

    static constexpr const char* SYNC_FILE_PATH = "/spiffs/sync.csv";

    FlashLogger() = default;
    ~FlashLogger();

    FlashLogger(const FlashLogger&) = delete;
    FlashLogger& operator=(const FlashLogger&) = delete;

    esp_err_t init();
    esp_err_t append(const SensorData& data, const std::string& location);
    esp_err_t streamFile(ChunkWriter writer, void* ctx) const;
    esp_err_t clear();
    FlashStats getStats() const;

    // Atomowo przygotowuje plik do wysylki (logs.csv -> sync.csv)
    bool beginSync();
    // Usuwa sync.csv po potwierdzeniu wysylki przez Supabase
    void completeSync();

private:
    static size_t countLinesInFile(const char* path);
    static bool streamSingleFile(const char* path, ChunkWriter writer, void* ctx);

    bool mounted_ = false;
    size_t recordCount_ = 0;
    mutable SemaphoreHandle_t mutex_ = nullptr;
};