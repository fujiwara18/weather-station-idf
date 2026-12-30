#include "sensors/Dht11Sensor.hpp"

#include <cstdint>

#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/task.h"

Dht11Sensor::Dht11Sensor(gpio_num_t pin) : pin_(pin) {}

esp_err_t Dht11Sensor::init() {
    gpio_config_t cfg{};
    cfg.pin_bit_mask = (1ULL << static_cast<uint32_t>(pin_));
    cfg.mode = GPIO_MODE_INPUT_OUTPUT_OD;
    cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    cfg.intr_type = GPIO_INTR_DISABLE;

    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        return err;
    }

    // Stan spoczynkowy magistrali 1-wire DHT11 to stan wysoki
    gpio_set_level(pin_, 1);
    return ESP_OK;
}

bool Dht11Sensor::waitForLevel(int expectedLevel, int timeoutUs) const {
    const int64_t start = esp_timer_get_time();
    while (gpio_get_level(pin_) != expectedLevel) {
        if ((esp_timer_get_time() - start) > timeoutUs) {
            return false;
        }
    }
    return true;
}

esp_err_t Dht11Sensor::read(EnvReading& out) {
    uint8_t bytes[5] = {0};

    // 1. Sygnał startu: min. 18 ms stanu niskiego (poza sekcją krytyczną)
    gpio_set_level(pin_, 0);
    vTaskDelay(pdMS_TO_TICKS(20));

    // 2. Odczyt 40 bitów z zablokowanym przełączaniem wątków
    portENTER_CRITICAL(&mux_);

    gpio_set_level(pin_, 1);
    esp_rom_delay_us(20);

    bool ok = waitForLevel(0, 100)   // odpowiedź DHT11: ~80 us LOW
           && waitForLevel(1, 100)   // odpowiedź DHT11: ~80 us HIGH
           && waitForLevel(0, 100);  // start pierwszego bitu

    if (ok) {
        for (int i = 0; i < 40; ++i) {
            if (!waitForLevel(1, 100)) {
                ok = false;
                break;
            }
            const int64_t highStart = esp_timer_get_time();
            if (!waitForLevel(0, 100)) {
                ok = false;
                break;
            }
            const int64_t highDuration = esp_timer_get_time() - highStart;

            bytes[i / 8] <<= 1;
            if (highDuration > 45) { // ~26 us oznacza bit 0, ~70 us oznacza bit 1
                bytes[i / 8] |= 1;
            }
        }
    }

    portEXIT_CRITICAL(&mux_);

    if (!ok) {
        return ESP_ERR_TIMEOUT;
    }

    const uint8_t checksum = static_cast<uint8_t>(bytes[0] + bytes[1] + bytes[2] + bytes[3]);
    if (checksum != bytes[4]) {
        return ESP_ERR_INVALID_CRC;
    }

    out.humidityPct = static_cast<float>(bytes[0]) + static_cast<float>(bytes[1]) * 0.1f;
    out.temperatureC = static_cast<float>(bytes[2]) + static_cast<float>(bytes[3]) * 0.1f;
    out.pressureHpa = 0.0f;
    out.hasPressure = false;

    return ESP_OK;
}