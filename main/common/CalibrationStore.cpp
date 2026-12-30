#include "common/CalibrationStore.hpp"

#include <cctype>

#include "esp_log.h"
#include "nvs.h"

namespace {
constexpr const char* TAG = "CALIBRATION";
constexpr const char* NVS_NAMESPACE = "weather";
constexpr const char* KEY_MQ_BASE = "mq_base_mv";
constexpr const char* KEY_LOCATION = "location";
}

CalibrationStore::~CalibrationStore() {
    if (locMutex_ != nullptr) {
        vSemaphoreDelete(locMutex_);
        locMutex_ = nullptr;
    }
}

std::string CalibrationStore::sanitizeLocation(const std::string& raw) {
    std::string out;
    out.reserve(60);
    for (char c : raw) {
        const unsigned char uc = static_cast<unsigned char>(c);
        // Blokujemy znaki kontrolne oraz znaki psujące CSV i JSON
        if (uc < 0x20 || c == ',' || c == '"' || c == '\\') {
            continue;
        }
        out.push_back(c);
        if (out.size() >= 60) {
            break;
        }
    }
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.front()))) {
        out.erase(out.begin());
    }
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) {
        out.pop_back();
    }
    return out;
}

esp_err_t CalibrationStore::load() {
    if (locMutex_ == nullptr) {
        locMutex_ = xSemaphoreCreateMutex();
        if (locMutex_ == nullptr) {
            return ESP_ERR_NO_MEM;
        }
    }

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "Brak zapisanych ustawien - baza=%d mV, lokalizacja=%s",
                 DEFAULT_BASELINE_MV, DEFAULT_LOCATION);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Blad otwarcia NVS (%s) - uzywam domyslnych wartosci",
                 esp_err_to_name(err));
        return err;
    }

    int32_t storedBase = DEFAULT_BASELINE_MV;
    if (nvs_get_i32(handle, KEY_MQ_BASE, &storedBase) == ESP_OK &&
        storedBase >= MIN_VALID_MV && storedBase <= MAX_VALID_MV) {
        baselineMv_.store(static_cast<int>(storedBase));
        saved_.store(true);
        ESP_LOGI(TAG, "Wczytano baze MQ-135 z NVS: %d mV", static_cast<int>(storedBase));
    }

    size_t locLen = 0;
    if (nvs_get_str(handle, KEY_LOCATION, nullptr, &locLen) == ESP_OK &&
        locLen > 1 && locLen <= 64) {
        std::string buf(locLen, '\0');
        if (nvs_get_str(handle, KEY_LOCATION, buf.data(), &locLen) == ESP_OK) {
            buf.resize(locLen - 1); // bez końcowego '\0'
            std::string clean = sanitizeLocation(buf);
            if (!clean.empty() && xSemaphoreTake(locMutex_, portMAX_DELAY) == pdTRUE) {
                location_ = clean;
                xSemaphoreGive(locMutex_);
                ESP_LOGI(TAG, "Wczytano lokalizacje z NVS: %s", clean.c_str());
            }
        }
    }

    nvs_close(handle);
    return ESP_OK;
}

esp_err_t CalibrationStore::saveBaselineMv(int baselineMv) {
    if (baselineMv < MIN_VALID_MV || baselineMv > MAX_VALID_MV) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_i32(handle, KEY_MQ_BASE, static_cast<int32_t>(baselineMv));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err == ESP_OK) {
        baselineMv_.store(baselineMv);
        saved_.store(true);
        ESP_LOGI(TAG, "Zapisano nowa baze MQ-135 w NVS: %d mV", baselineMv);
    }
    return err;
}

esp_err_t CalibrationStore::saveLocation(const std::string& rawLocation) {
    std::string clean = sanitizeLocation(rawLocation);
    if (clean.empty()) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_str(handle, KEY_LOCATION, clean.c_str());
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err == ESP_OK && locMutex_ != nullptr &&
        xSemaphoreTake(locMutex_, portMAX_DELAY) == pdTRUE) {
        location_ = clean;
        xSemaphoreGive(locMutex_);
        ESP_LOGI(TAG, "Zapisano lokalizacje w NVS: %s", clean.c_str());
    }
    return err;
}

std::string CalibrationStore::getLocation() const {
    if (locMutex_ == nullptr || xSemaphoreTake(locMutex_, portMAX_DELAY) != pdTRUE) {
        return DEFAULT_LOCATION;
    }
    std::string copy = location_;
    xSemaphoreGive(locMutex_);
    return copy;
}