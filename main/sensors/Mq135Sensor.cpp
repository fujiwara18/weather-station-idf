#include "sensors/Mq135Sensor.hpp"

#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"

namespace {
constexpr const char* TAG = "MQ135";
}

Mq135Sensor::Mq135Sensor(adc_channel_t channel, float dividerFactor)
    : channel_(channel), dividerFactor_(dividerFactor) {}

Mq135Sensor::~Mq135Sensor() {
    if (caliHandle_ != nullptr) {
#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
        adc_cali_delete_scheme_line_fitting(caliHandle_);
#endif
        caliHandle_ = nullptr;
    }
    if (adcHandle_ != nullptr) {
        adc_oneshot_del_unit(adcHandle_);
        adcHandle_ = nullptr;
    }
}

esp_err_t Mq135Sensor::init() {
    adc_oneshot_unit_init_cfg_t unitCfg{};
    unitCfg.unit_id = ADC_UNIT_1;

    esp_err_t err = adc_oneshot_new_unit(&unitCfg, &adcHandle_);
    if (err != ESP_OK) {
        return err;
    }

    adc_oneshot_chan_cfg_t chanCfg{};
    chanCfg.atten = ADC_ATTEN_DB_12;
    chanCfg.bitwidth = ADC_BITWIDTH_DEFAULT;

    err = adc_oneshot_config_channel(adcHandle_, channel_, &chanCfg);
    if (err != ESP_OK) {
        return err;
    }

#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t caliCfg{};
    caliCfg.unit_id = ADC_UNIT_1;
    caliCfg.atten = ADC_ATTEN_DB_12;
    caliCfg.bitwidth = ADC_BITWIDTH_DEFAULT;

    if (adc_cali_create_scheme_line_fitting(&caliCfg, &caliHandle_) == ESP_OK) {
        calibrated_ = true;
        ESP_LOGI(TAG, "Kalibracja ADC (Line Fitting) aktywna");
    } else {
        ESP_LOGW(TAG, "Kalibracja ADC niedostepna - uzyte przyblizenie liniowe");
    }
#endif

    return ESP_OK;
}

esp_err_t Mq135Sensor::read(Mq135Reading& out, int samples) {
    if (adcHandle_ == nullptr || samples <= 0) {
        return ESP_ERR_INVALID_STATE;
    }

    int sum = 0;
    for (int i = 0; i < samples; ++i) {
        int value = 0;
        esp_err_t err = adc_oneshot_read(adcHandle_, channel_, &value);
        if (err != ESP_OK) {
            return err;
        }
        sum += value;
    }

    out.raw = sum / samples;

    if (calibrated_) {
        adc_cali_raw_to_voltage(caliHandle_, out.raw, &out.pinMv);
    } else {
        out.pinMv = (out.raw * 3100) / 4095;
    }

    out.sensorMv = static_cast<int>(static_cast<float>(out.pinMv) * dividerFactor_);
    return ESP_OK;
}