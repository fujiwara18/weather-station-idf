#pragma once

#include <cstdint>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

class I2cBus {
public:
    class Lock {
    public:
        explicit Lock(I2cBus& bus, TickType_t timeout = portMAX_DELAY);
        ~Lock();

        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;

        bool isLocked() const { return locked_; }

    private:
        SemaphoreHandle_t mutex_;
        bool locked_;
    };

    I2cBus() = default;
    ~I2cBus();

    I2cBus(const I2cBus&) = delete;
    I2cBus& operator=(const I2cBus&) = delete;

    esp_err_t init(gpio_num_t sdaPin, gpio_num_t sclPin, i2c_port_num_t port = I2C_NUM_0);
    bool probe(uint8_t address, int timeoutMs = 50) const;
    i2c_master_bus_handle_t handle() const { return busHandle_; }

private:
    friend class Lock;

    i2c_master_bus_handle_t busHandle_ = nullptr;
    SemaphoreHandle_t mutex_ = nullptr;
};