#include "common/I2cBus.hpp"

I2cBus::Lock::Lock(I2cBus& bus, TickType_t timeout)
    : mutex_(bus.mutex_), locked_(false) {
    if (mutex_ != nullptr) {
        locked_ = (xSemaphoreTake(mutex_, timeout) == pdTRUE);
    }
}

I2cBus::Lock::~Lock() {
    if (locked_ && mutex_ != nullptr) {
        xSemaphoreGive(mutex_);
    }
}

I2cBus::~I2cBus() {
    if (busHandle_ != nullptr) {
        i2c_del_master_bus(busHandle_);
        busHandle_ = nullptr;
    }
    if (mutex_ != nullptr) {
        vSemaphoreDelete(mutex_);
        mutex_ = nullptr;
    }
}

esp_err_t I2cBus::init(gpio_num_t sdaPin, gpio_num_t sclPin, i2c_port_num_t port) {
    if (busHandle_ != nullptr) {
        return ESP_OK;
    }

    mutex_ = xSemaphoreCreateMutex();
    if (mutex_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    i2c_master_bus_config_t cfg{};
    cfg.i2c_port = port;
    cfg.sda_io_num = sdaPin;
    cfg.scl_io_num = sclPin;
    cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    cfg.glitch_ignore_cnt = 7;
    cfg.flags.enable_internal_pullup = true;

    esp_err_t err = i2c_new_master_bus(&cfg, &busHandle_);
    if (err != ESP_OK) {
        vSemaphoreDelete(mutex_);
        mutex_ = nullptr;
    }
    return err;
}

bool I2cBus::probe(uint8_t address, int timeoutMs) const {
    if (busHandle_ == nullptr) {
        return false;
    }
    return i2c_master_probe(busHandle_, address, timeoutMs) == ESP_OK;
}