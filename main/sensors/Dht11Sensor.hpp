#pragma once

#include "freertos/FreeRTOS.h"
#include "driver/gpio.h"
#include "sensors/IEnvSensor.hpp"

class Dht11Sensor : public IEnvSensor {
public:
    explicit Dht11Sensor(gpio_num_t pin);

    esp_err_t init() override;
    esp_err_t read(EnvReading& out) override;
    const char* name() const override { return "DHT11"; }

private:
    bool waitForLevel(int expectedLevel, int timeoutUs) const;

    gpio_num_t pin_;
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};