#include "common/FlashLogger.hpp"

#include <cinttypes>
#include <cstdio>
#include <ctime>

#include "esp_log.h"
#include "esp_spiffs.h"

namespace {
constexpr const char* TAG = "FLASH_LOG";
constexpr const char* PARTITION_LABEL = "storage";
constexpr const char* BASE_PATH = "/spiffs";
constexpr const char* LOG_FILE_PATH = "/spiffs/logs.csv";
constexpr size_t MIN_FREE_BYTES = 16384; // zostawiamy 16 KB rezerwy dla SPIFFS
}

FlashLogger::~FlashLogger() {
    if (mounted_) {
        esp_vfs_spiffs_unregister(PARTITION_LABEL);
        mounted_ = false;
    }
    if (mutex_ != nullptr) {
        vSemaphoreDelete(mutex_);
        mutex_ = nullptr;
    }
}

size_t FlashLogger::countLinesUnlocked() const {
    FILE* f = std::fopen(LOG_FILE_PATH, "r");
    if (f == nullptr) {
        return 0;
    }

    size_t lines = 0;
    char buf[256];
    while (std::fgets(buf, sizeof(buf), f) != nullptr) {
        if (buf[0] != '\0' && buf[0] != '\n') {
            ++lines;
        }
    }
    std::fclose(f);
    return lines;
}

esp_err_t FlashLogger::init() {
    if (mounted_) {
        return ESP_OK;
    }

    mutex_ = xSemaphoreCreateMutex();
    if (mutex_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    esp_vfs_spiffs_conf_t conf{};
    conf.base_path = BASE_PATH;
    conf.partition_label = PARTITION_LABEL;
    conf.max_files = 4;
    conf.format_if_mount_failed = true;

    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Blad montowania SPIFFS (%s)", esp_err_to_name(err));
        return err;
    }

    mounted_ = true;
    recordCount_ = countLinesUnlocked();

    size_t total = 0;
    size_t used = 0;
    esp_spiffs_info(PARTITION_LABEL, &total, &used);
    ESP_LOGI(TAG, "SPIFFS gotowy: %zu rekordow | %zu/%zu KB zajete",
             recordCount_, used / 1024, total / 1024);
    return ESP_OK;
}

esp_err_t FlashLogger::append(const SensorData& data, const std::string& location) {
    if (!mounted_ || mutex_ == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(mutex_, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    size_t total = 0;
    size_t used = 0;
    if (esp_spiffs_info(PARTITION_LABEL, &total, &used) == ESP_OK &&
        (total - used) < MIN_FREE_BYTES) {
        xSemaphoreGive(mutex_);
        ESP_LOGW(TAG, "Brak miejsca na partycji SPIFFS - pominieto zapis");
        return ESP_ERR_NO_MEM;
    }

    FILE* f = std::fopen(LOG_FILE_PATH, "a");
    if (f == nullptr) {
        xSemaphoreGive(mutex_);
        ESP_LOGE(TAG, "Nie udalo sie otworzyc pliku %s do zapisu", LOG_FILE_PATH);
        return ESP_FAIL;
    }

    const time_t now = std::time(nullptr);
    const int64_t epochSec = (now >= 1700000000) ? static_cast<int64_t>(now) : 0;

    const int written = std::fprintf(
        f,
        "%" PRId64 ",%s,%.1f,%.1f,%.1f,%d,%d,%d,%d\n",
        epochSec,
        location.c_str(),
        data.temperatureC,
        data.humidityPct,
        data.pressureHpa,
        data.hasPressure ? 1 : 0,
        data.airQualityPct,
        data.airQualityMv,
        data.envValid ? 1 : 0);

    std::fclose(f);

    if (written <= 0) {
        xSemaphoreGive(mutex_);
        return ESP_FAIL;
    }

    ++recordCount_;
    ESP_LOGI(TAG, "Zapisano rekord #%zu (epoch=%" PRId64 ", miejsce=%s)",
             recordCount_, epochSec, location.c_str());

    xSemaphoreGive(mutex_);
    return ESP_OK;
}

esp_err_t FlashLogger::streamFile(ChunkWriter writer, void* ctx) const {
    if (!mounted_ || mutex_ == nullptr || writer == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(mutex_, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    FILE* f = std::fopen(LOG_FILE_PATH, "r");
    if (f == nullptr) {
        xSemaphoreGive(mutex_);
        return ESP_OK; // brak pliku = 0 rekordów
    }

    char buf[512];
    bool ok = true;
    while (ok) {
        const size_t n = std::fread(buf, 1, sizeof(buf), f);
        if (n == 0) {
            break;
        }
        ok = writer(buf, n, ctx);
    }

    std::fclose(f);
    xSemaphoreGive(mutex_);
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t FlashLogger::clear() {
    if (!mounted_ || mutex_ == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(mutex_, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    std::remove(LOG_FILE_PATH);
    recordCount_ = 0;
    ESP_LOGI(TAG, "Wyczyszczono lokalne logi w SPIFFS");

    xSemaphoreGive(mutex_);
    return ESP_OK;
}

FlashStats FlashLogger::getStats() const {
    FlashStats stats{};
    if (!mounted_ || mutex_ == nullptr) {
        return stats;
    }
    if (xSemaphoreTake(mutex_, pdMS_TO_TICKS(200)) != pdTRUE) {
        return stats;
    }

    stats.recordCount = recordCount_;
    esp_spiffs_info(PARTITION_LABEL, &stats.totalBytes, &stats.usedBytes);

    xSemaphoreGive(mutex_);
    return stats;
}