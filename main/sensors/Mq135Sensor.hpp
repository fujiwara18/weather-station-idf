#pragma once

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"

struct Mq135Reading {
    int raw = 0;       // uśredniony odczyt ADC (0-4095)
    int pinMv = 0;     // napięcie na pinie GPIO34 (za dzielnikiem)
    int sensorMv = 0;  // odtworzone napięcie na wyjściu AO (przed dzielnikiem)
};

class Mq135Sensor {
public:
    explicit Mq135Sensor(adc_channel_t channel, float dividerFactor = 2.0f);
    ~Mq135Sensor();

    Mq135Sensor(const Mq135Sensor&) = delete;
    Mq135Sensor& operator=(const Mq135Sensor&) = delete;

    esp_err_t init();
    esp_err_t read(Mq135Reading& out, int samples = 16);

private:
    adc_channel_t channel_;
    float dividerFactor_;
    adc_oneshot_unit_handle_t adcHandle_ = nullptr;
    adc_cali_handle_t caliHandle_ = nullptr;
    bool calibrated_ = false;
};