#include "common/CalibrationStore.hpp"

#include "esp_log.h"
#include "nvs.h"

namespace {
constexpr const char* TAG = "CALIBRATION";
constexpr const char* NVS_NAMESPACE = "weather";
constexpr const char* KEY_MQ_BASE = "mq_base_mv";
}

esp_err_t CalibrationStore::load() {
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "Brak zapisanej kalibracji - uzywam domyslnej bazy %d mV",
                 DEFAULT_BASELINE_MV);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Nie udalo sie otworzyc NVS (%s) - uzywam domyslnej bazy",
                 esp_err_to_name(err));
        return err;
    }

    int32_t stored = DEFAULT_BASELINE_MV;
    err = nvs_get_i32(handle, KEY_MQ_BASE, &stored);
    nvs_close(handle);

    if (err == ESP_OK && stored >= MIN_VALID_MV && stored <= MAX_VALID_MV) {
        baselineMv_.store(static_cast<int>(stored));
        saved_.store(true);
        ESP_LOGI(TAG, "Wczytano baze MQ-135 z NVS: %d mV", static_cast<int>(stored));
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Brak wpisu bazy w NVS - uzywam domyslnej: %d mV", DEFAULT_BASELINE_MV);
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