#pragma once

#include <cstdint>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "common/I2cBus.hpp"
#include "sensors/IEnvSensor.hpp"

class Bme280Sensor final : public IEnvSensor {
public:
    explicit Bme280Sensor(I2cBus& bus, uint8_t preferredAddress = 0x76);
    ~Bme280Sensor() override;

    Bme280Sensor(const Bme280Sensor&) = delete;
    Bme280Sensor& operator=(const Bme280Sensor&) = delete;

    esp_err_t init() override;
    esp_err_t read(EnvReading& out) override;
    const char* name() const override;

private:
    esp_err_t writeRegUnlocked(uint8_t reg, uint8_t value);
    esp_err_t readRegsUnlocked(uint8_t startReg, uint8_t* outBuf, size_t len);
    esp_err_t readCalibrationUnlocked();

    I2cBus& bus_;
    uint8_t preferredAddress_;
    uint8_t activeAddress_ = 0;
    i2c_master_dev_handle_t devHandle_ = nullptr;
    bool initialized_ = false;
    bool isBmp280_ = false;

    // Współczynniki kalibracyjne zapisane fabrycznie w EEPROM czujnika
    uint16_t digT1_ = 0;
    int16_t digT2_ = 0;
    int16_t digT3_ = 0;

    uint16_t digP1_ = 0;
    int16_t digP2_ = 0;
    int16_t digP3_ = 0;
    int16_t digP4_ = 0;
    int16_t digP5_ = 0;
    int16_t digP6_ = 0;
    int16_t digP7_ = 0;
    int16_t digP8_ = 0;
    int16_t digP9_ = 0;

    uint8_t digH1_ = 0;
    int16_t digH2_ = 0;
    uint8_t digH3_ = 0;
    int16_t digH4_ = 0;
    int16_t digH5_ = 0;
    int8_t digH6_ = 0;
};