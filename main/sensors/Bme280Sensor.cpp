#include "sensors/Bme280Sensor.hpp"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr const char* TAG = "BME280";

constexpr uint8_t REG_CALIB_TP = 0x88; // 26 bajtów (0x88..0xA1)
constexpr uint8_t REG_CHIP_ID  = 0xD0;
constexpr uint8_t REG_RESET    = 0xE0;
constexpr uint8_t REG_CALIB_H  = 0xE1; // 7 bajtów (0xE1..0xE7)
constexpr uint8_t REG_CTRL_HUM = 0xF2;
constexpr uint8_t REG_CTRL_MEAS = 0xF4;
constexpr uint8_t REG_CONFIG   = 0xF5;
constexpr uint8_t REG_DATA     = 0xF7; // 8 bajtów (P, T, H)

constexpr uint8_t CHIP_ID_BME280 = 0x60;
constexpr uint8_t CHIP_ID_BMP280 = 0x58;
constexpr uint8_t SOFT_RESET_CMD = 0xB6;

uint16_t readU16Le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

int16_t readS16Le(const uint8_t* p) {
    return static_cast<int16_t>(readU16Le(p));
}

} // namespace

Bme280Sensor::Bme280Sensor(I2cBus& bus, uint8_t preferredAddress)
    : bus_(bus), preferredAddress_(preferredAddress) {}

Bme280Sensor::~Bme280Sensor() {
    if (devHandle_ != nullptr) {
        i2c_master_bus_rm_device(devHandle_);
        devHandle_ = nullptr;
    }
}

const char* Bme280Sensor::name() const {
    return isBmp280_ ? "BMP280" : "BME280";
}

esp_err_t Bme280Sensor::writeRegUnlocked(uint8_t reg, uint8_t value) {
    const uint8_t pkt[2] = {reg, value};
    return i2c_master_transmit(devHandle_, pkt, sizeof(pkt), 100);
}

esp_err_t Bme280Sensor::readRegsUnlocked(uint8_t startReg, uint8_t* outBuf, size_t len) {
    return i2c_master_transmit_receive(devHandle_, &startReg, 1, outBuf, len, 100);
}

esp_err_t Bme280Sensor::readCalibrationUnlocked() {
    uint8_t tp[26]{};
    esp_err_t err = readRegsUnlocked(REG_CALIB_TP, tp, sizeof(tp));
    if (err != ESP_OK) {
        return err;
    }

    digT1_ = readU16Le(&tp[0]);
    digT2_ = readS16Le(&tp[2]);
    digT3_ = readS16Le(&tp[4]);

    digP1_ = readU16Le(&tp[6]);
    digP2_ = readS16Le(&tp[8]);
    digP3_ = readS16Le(&tp[10]);
    digP4_ = readS16Le(&tp[12]);
    digP5_ = readS16Le(&tp[14]);
    digP6_ = readS16Le(&tp[16]);
    digP7_ = readS16Le(&tp[18]);
    digP8_ = readS16Le(&tp[20]);
    digP9_ = readS16Le(&tp[22]);

    digH1_ = tp[25]; // rejestr 0xA1

    if (isBmp280_) {
        return ESP_OK;
    }

    uint8_t h[7]{};
    err = readRegsUnlocked(REG_CALIB_H, h, sizeof(h));
    if (err != ESP_OK) {
        return err;
    }

    digH2_ = readS16Le(&h[0]);
    digH3_ = h[2];

    uint16_t h4 = (static_cast<uint16_t>(h[3]) << 4) | (h[4] & 0x0FU);
    if ((h4 & 0x0800U) != 0U) {
        h4 |= 0xF000U;
    }
    digH4_ = static_cast<int16_t>(h4);

    uint16_t h5 = (static_cast<uint16_t>(h[5]) << 4) | ((h[4] >> 4) & 0x0FU);
    if ((h5 & 0x0800U) != 0U) {
        h5 |= 0xF000U;
    }
    digH5_ = static_cast<int16_t>(h5);

    digH6_ = static_cast<int8_t>(h[6]);
    return ESP_OK;
}

esp_err_t Bme280Sensor::init() {
    if (initialized_) {
        return ESP_OK;
    }

    const uint8_t altAddress = (preferredAddress_ == 0x76) ? 0x77 : 0x76;
    uint8_t chipId = 0;

    {
        I2cBus::Lock lock(bus_);
        if (!lock.isLocked()) {
            return ESP_ERR_TIMEOUT;
        }

        if (bus_.probe(preferredAddress_)) {
            activeAddress_ = preferredAddress_;
        } else if (bus_.probe(altAddress)) {
            activeAddress_ = altAddress;
        } else {
            ESP_LOGW(TAG, "Brak odpowiedzi BME280 pod adresami 0x%02X i 0x%02X",
                     preferredAddress_, altAddress);
            return ESP_ERR_NOT_FOUND;
        }

        i2c_device_config_t devCfg{};
        devCfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        devCfg.device_address = activeAddress_;
        devCfg.scl_speed_hz = 400000;

        esp_err_t err = i2c_master_bus_add_device(bus_.handle(), &devCfg, &devHandle_);
        if (err != ESP_OK) {
            return err;
        }

        err = readRegsUnlocked(REG_CHIP_ID, &chipId, 1);
        if (err != ESP_OK) {
            return err;
        }

        if (chipId == CHIP_ID_BME280) {
            isBmp280_ = false;
        } else if (chipId == CHIP_ID_BMP280) {
            isBmp280_ = true;
            ESP_LOGW(TAG, "Wykryto BMP280 (ID=0x58) zamiast BME280 (0x60) - brak wilgotnosci!");
        } else {
            ESP_LOGE(TAG, "Nieznany Chip ID pod 0x%02X: 0x%02X", activeAddress_, chipId);
            return ESP_ERR_INVALID_RESPONSE;
        }

        // Miękki reset układu przed wczytaniem kalibracji
        writeRegUnlocked(REG_RESET, SOFT_RESET_CMD);
    }

    vTaskDelay(pdMS_TO_TICKS(10));

    {
        I2cBus::Lock lock(bus_);
        if (!lock.isLocked()) {
            return ESP_ERR_TIMEOUT;
        }

        esp_err_t err = readCalibrationUnlocked();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Blad odczytu kalibracji BME280: %s", esp_err_to_name(err));
            return err;
        }

        // Filtr IIR wyłączony, tryb uśpiony (wybudzamy w Forced Mode przy każdym odczycie)
        err = writeRegUnlocked(REG_CONFIG, 0x00);
        if (err != ESP_OK) {
            return err;
        }
    }

    initialized_ = true;
    ESP_LOGI(TAG, "%s zainicjalizowany pod adresem 0x%02X (Chip ID=0x%02X)",
             name(), activeAddress_, chipId);
    return ESP_OK;
}

esp_err_t Bme280Sensor::read(EnvReading& out) {
    if (!initialized_ || devHandle_ == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }

    // 1. Wyzwolenie pojedynczego pomiaru (Forced Mode: osrs_t=x1, osrs_p=x1, osrs_h=x1)
    {
        I2cBus::Lock lock(bus_);
        if (!lock.isLocked()) {
            return ESP_ERR_TIMEOUT;
        }

        esp_err_t err = ESP_OK;
        if (!isBmp280_) {
            err = writeRegUnlocked(REG_CTRL_HUM, 0x01);
            if (err != ESP_OK) {
                return err;
            }
        }
        // ctrl_meas = (001 << 5) | (001 << 2) | 01 = 0x25
        err = writeRegUnlocked(REG_CTRL_MEAS, 0x25);
        if (err != ESP_OK) {
            return err;
        }
    }

    // Czas konwersji przy oversamplingu x1 to maks. ~9.3 ms (czekamy bez blokowania I2C)
    vTaskDelay(pdMS_TO_TICKS(20));

    // 2. Odczyt surowych bajtów z rejestrów 0xF7..0xFE
    uint8_t raw[8]{};
    {
        I2cBus::Lock lock(bus_);
        if (!lock.isLocked()) {
            return ESP_ERR_TIMEOUT;
        }
        const size_t bytesToRead = isBmp280_ ? 6 : 8;
        esp_err_t err = readRegsUnlocked(REG_DATA, raw, bytesToRead);
        if (err != ESP_OK) {
            return err;
        }
    }

    const int32_t adcP = (static_cast<int32_t>(raw[0]) << 12) |
                         (static_cast<int32_t>(raw[1]) << 4) |
                         (static_cast<int32_t>(raw[2]) >> 4);
    const int32_t adcT = (static_cast<int32_t>(raw[3]) << 12) |
                         (static_cast<int32_t>(raw[4]) << 4) |
                         (static_cast<int32_t>(raw[5]) >> 4);
    const int32_t adcH = (static_cast<int32_t>(raw[6]) << 8) |
                         static_cast<int32_t>(raw[7]);

    if (adcT == 0x80000 || adcP == 0x80000) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    // 3. Kompensacja temperatury (wzór z noty katalogowej Bosch BME280)
    const int32_t tVar1 = ((((adcT >> 3) - (static_cast<int32_t>(digT1_) << 1))) *
                           static_cast<int32_t>(digT2_)) >> 11;
    const int32_t tVar2 = (((((adcT >> 4) - static_cast<int32_t>(digT1_)) *
                             ((adcT >> 4) - static_cast<int32_t>(digT1_))) >> 12) *
                           static_cast<int32_t>(digT3_)) >> 14;
    const int32_t tFine = tVar1 + tVar2;
    const float tempC = static_cast<float>((tFine * 5 + 128) >> 8) / 100.0f;

    // 4. Kompensacja ciśnienia (64-bitowa precyzja -> wynik w hPa)
    int64_t pVar1 = static_cast<int64_t>(tFine) - 128000;
    int64_t pVar2 = pVar1 * pVar1 * static_cast<int64_t>(digP6_);
    pVar2 = pVar2 + ((pVar1 * static_cast<int64_t>(digP5_)) << 17);
    pVar2 = pVar2 + (static_cast<int64_t>(digP4_) << 35);
    pVar1 = ((pVar1 * pVar1 * static_cast<int64_t>(digP3_)) >> 8) +
            ((pVar1 * static_cast<int64_t>(digP2_)) << 12);
    pVar1 = (((static_cast<int64_t>(1) << 47) + pVar1) *
             static_cast<int64_t>(digP1_)) >> 33;

    float pressHpa = 0.0f;
    if (pVar1 != 0) {
        int64_t p = 1048576 - adcP;
        p = (((p << 31) - pVar2) * 3125) / pVar1;
        pVar1 = (static_cast<int64_t>(digP9_) * (p >> 13) * (p >> 13)) >> 25;
        pVar2 = (static_cast<int64_t>(digP8_) * p) >> 19;
        p = ((p + pVar1 + pVar2) >> 8) + (static_cast<int64_t>(digP7_) << 4);
        pressHpa = static_cast<float>(p) / 25600.0f;
    }

    // 5. Kompensacja wilgotności (tylko BME280)
    float humPct = 0.0f;
    if (!isBmp280_ && adcH != 0x8000) {
        int32_t v = tFine - 76800;
        v = (((((adcH << 14) - (static_cast<int32_t>(digH4_) << 20) -
                (static_cast<int32_t>(digH5_) * v)) + 16384) >> 15) *
             (((((((v * static_cast<int32_t>(digH6_)) >> 10) *
                  (((v * static_cast<int32_t>(digH3_)) >> 11) + 32768)) >> 10) +
                2097152) * static_cast<int32_t>(digH2_) + 8192) >> 14));
        v = v - (((((v >> 15) * (v >> 15)) >> 7) * static_cast<int32_t>(digH1_)) >> 4);
        if (v < 0) {
            v = 0;
        }
        if (v > 419430400) {
            v = 419430400;
        }
        humPct = static_cast<float>(v >> 12) / 1024.0f;
    }

    out.temperatureC = tempC;
    out.humidityPct = humPct;
    out.pressureHpa = pressHpa;
    out.hasPressure = (pressHpa > 300.0f && pressHpa < 1200.0f);
    return ESP_OK;
}