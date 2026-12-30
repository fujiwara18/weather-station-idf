#include <cinttypes>
#include <cstdint>
#include <memory>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "common/Types.hpp"
#include "sensors/Dht11Sensor.hpp"
#include "sensors/IEnvSensor.hpp"
#include "sensors/Mq135Sensor.hpp"

namespace {

constexpr const char* TAG_MAIN = "APP";
constexpr const char* TAG_SENS = "SENSOR_TASK";
constexpr const char* TAG_CONS = "DISPLAY_TASK";

constexpr gpio_num_t DHT_PIN = GPIO_NUM_4;
constexpr adc_channel_t MQ135_ADC_CH = ADC_CHANNEL_6; // GPIO 34 na ESP32 (ADC1)

QueueHandle_t g_sensorQueue = nullptr;

void sensorTask(void* /*pvParameters*/) {
    // W Etapie 6 podmienisz tylko tę jedną linijkę na Bme280Sensor
    std::unique_ptr<IEnvSensor> envSensor = std::make_unique<Dht11Sensor>(DHT_PIN);
    Mq135Sensor mq135(MQ135_ADC_CH, 2.0f);

    if (envSensor->init() != ESP_OK) {
        ESP_LOGE(TAG_SENS, "Blad inicjalizacji %s", envSensor->name());
    } else {
        ESP_LOGI(TAG_SENS, "Zainicjalizowano czujnik: %s", envSensor->name());
    }

    if (mq135.init() != ESP_OK) {
        ESP_LOGE(TAG_SENS, "Blad inicjalizacji MQ-135 (ADC1_CH6 / GPIO34)");
    }

    // DHT11 wymaga min. 1 s po włączeniu zasilania przed pierwszym pomiarem
    vTaskDelay(pdMS_TO_TICKS(1500));

    TickType_t lastWakeTime = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(2000);

    while (true) {
        SensorData data{};
        data.uptimeSec = static_cast<uint32_t>(esp_timer_get_time() / 1'000'000ULL);

        EnvReading env{};
        esp_err_t envErr = envSensor->read(env);
        if (envErr == ESP_OK) {
            data.temperatureC = env.temperatureC;
            data.humidityPct = env.humidityPct;
            data.pressureHpa = env.pressureHpa;
            data.hasPressure = env.hasPressure;
            data.envValid = true;
        } else {
            ESP_LOGW(TAG_SENS, "Blad odczytu %s: %s", envSensor->name(), esp_err_to_name(envErr));
        }

        Mq135Reading mq{};
        if (mq135.read(mq) == ESP_OK) {
            data.airQualityRaw = mq.raw;
            data.airQualityMv = mq.sensorMv;
        } else {
            ESP_LOGW(TAG_SENS, "Blad odczytu MQ-135");
        }

        if (xQueueSend(g_sensorQueue, &data, pdMS_TO_TICKS(100)) != pdPASS) {
            ESP_LOGW(TAG_SENS, "Kolejka pelna - pominieto probke");
        }

        vTaskDelayUntil(&lastWakeTime, period);
    }
}

void consumerTask(void* /*pvParameters*/) {
    SensorData received{};

    while (true) {
        if (xQueueReceive(g_sensorQueue, &received, portMAX_DELAY) == pdPASS) {
            if (received.envValid) {
                ESP_LOGI(TAG_CONS,
                         "T=%.1f C | H=%.1f %% | MQ135 raw=%d (~%d mV na AO) | up=%" PRIu32 "s | heap=%" PRIu32 "B",
                         received.temperatureC,
                         received.humidityPct,
                         received.airQualityRaw,
                         received.airQualityMv,
                         received.uptimeSec,
                         esp_get_free_heap_size());
            } else {
                ESP_LOGW(TAG_CONS,
                         "DHT11 brak odczytu | MQ135 raw=%d (~%d mV na AO) | up=%" PRIu32 "s",
                         received.airQualityRaw,
                         received.airQualityMv,
                         received.uptimeSec);
            }
        }
    }
}

} // namespace

extern "C" void app_main(void) {
    ESP_LOGI(TAG_MAIN, "Start stacji pogodowej (Etap 2: IEnvSensor + DHT11 + MQ-135)");

    g_sensorQueue = xQueueCreate(5, sizeof(SensorData));
    if (g_sensorQueue == nullptr) {
        ESP_LOGE(TAG_MAIN, "Nie udalo sie utworzyc kolejki!");
        return;
    }

    xTaskCreate(sensorTask, "sensor_task", 4096, nullptr, 5, nullptr);
    xTaskCreate(consumerTask, "consumer_task", 4096, nullptr, 4, nullptr);
}