#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <memory>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "common/CalibrationStore.hpp"
#include "common/FlashLogger.hpp"
#include "common/HistoryBuffer.hpp"
#include "common/I2cBus.hpp"
#include "common/Types.hpp"
#include "display/OledDisplay.hpp"
#include "sensors/Bme280Sensor.hpp"
#include "sensors/Dht11Sensor.hpp"
#include "sensors/IEnvSensor.hpp"
#include "sensors/Mq135Sensor.hpp"
#include "web/SupabaseSync.hpp"
#include "web/WebServer.hpp"
#include "web/WifiAp.hpp"

namespace {

constexpr const char* TAG_MAIN = "APP";
constexpr const char* TAG_SENS = "SENSOR_TASK";
constexpr const char* TAG_DISP = "DISPLAY_TASK";

constexpr gpio_num_t DHT_PIN = GPIO_NUM_4;
constexpr adc_channel_t MQ135_ADC_CH = ADC_CHANNEL_6; // GPIO 34 (ADC1)
constexpr gpio_num_t I2C_SDA_PIN = GPIO_NUM_21;
constexpr gpio_num_t I2C_SCL_PIN = GPIO_NUM_22;
constexpr uint8_t OLED_I2C_ADDR = 0x3C;
constexpr uint8_t BME280_I2C_ADDR = 0x76;

constexpr const char* WIFI_AP_SSID = "Stacja-Pogodowa-ESP32";
constexpr const char* WIFI_AP_PASS = "Stacja1234"; // min. 8 znakow
constexpr int64_t FLASH_LOG_INTERVAL_US = 60'000'000LL; // zapis co 60 s

QueueHandle_t g_sensorQueue = nullptr;
I2cBus g_i2cBus;
HistoryBuffer<60> g_history;
CalibrationStore g_calibration;
FlashLogger g_flashLogger;
SupabaseSync g_supabaseSync(g_flashLogger);
std::unique_ptr<WebServer> g_webServer;

void sensorTask(void* /*pvParameters*/) {
    // Oba czujniki pracuja rownolegle: BME280 (I2C) jako glowny, DHT11 (GPIO 4)
    // jako porownawczy i awaryjny fallback dla temperatury/wilgotnosci.
    Bme280Sensor bme(g_i2cBus, BME280_I2C_ADDR);
    const bool bmeReady = (bme.init() == ESP_OK);
    if (bmeReady) {
        ESP_LOGI(TAG_SENS, "Aktywny czujnik glowny: %s", bme.name());
    } else {
        ESP_LOGW(TAG_SENS, "BME280 niedostepny - DHT11 bedzie awaryjnym zrodlem T/H");
    }

    Dht11Sensor dht(DHT_PIN);
    const bool dhtReady = (dht.init() == ESP_OK);
    if (dhtReady) {
        ESP_LOGI(TAG_SENS, "Aktywny czujnik porownawczy: %s", dht.name());
    } else {
        ESP_LOGE(TAG_SENS, "Blad inicjalizacji %s", dht.name());
    }

    Mq135Sensor mq135(MQ135_ADC_CH, 2.0f);
    if (mq135.init() != ESP_OK) {
        ESP_LOGE(TAG_SENS, "Blad inicjalizacji MQ-135");
    }

    vTaskDelay(pdMS_TO_TICKS(1500));

    TickType_t lastWakeTime = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(2000);
    int64_t lastFlashLogUs = esp_timer_get_time();

    while (true) {
        SensorData data{};
        const int64_t nowUs = esp_timer_get_time();
        data.uptimeSec = static_cast<uint32_t>(nowUs / 1'000'000ULL);

        // 1) BME280 (I2C) - blokada magistrali realizowana wewnatrz sterownika
        if (bmeReady) {
            EnvReading env{};
            const esp_err_t err = bme.read(env);
            if (err == ESP_OK) {
                data.temperatureC = env.temperatureC;
                data.humidityPct = env.humidityPct;
                data.pressureHpa = env.pressureHpa;
                data.hasPressure = env.hasPressure;
                data.envValid = true;
                data.bmeValid = true;
            } else {
                ESP_LOGW(TAG_SENS, "Blad odczytu %s: %s", bme.name(), esp_err_to_name(err));
            }
        }

        // 2) DHT11 (GPIO 4) - zawsze odczytywany niezaleznie od BME280
        if (dhtReady) {
            EnvReading env{};
            const esp_err_t err = dht.read(env);
            if (err == ESP_OK) {
                data.dhtTemperatureC = env.temperatureC;
                data.dhtHumidityPct = env.humidityPct;
                data.dhtValid = true;
            } else {
                ESP_LOGW(TAG_SENS, "Blad odczytu %s: %s", dht.name(), esp_err_to_name(err));
            }
        }

        // 3) Fallback: brak BME280 -> glowne pola T/H z DHT11 (SPIFFS/OLED/Supabase bez zmian)
        if (!data.bmeValid && data.dhtValid) {
            data.temperatureC = data.dhtTemperatureC;
            data.humidityPct = data.dhtHumidityPct;
            data.envValid = true;
        }

        Mq135Reading mq{};
        if (mq135.read(mq) == ESP_OK) {
            const int mqBaselineMv = g_calibration.getBaselineMv();
            data.airQualityRaw = mq.raw;
            data.airQualityMv = mq.sensorMv;
            data.airQualityPct = computeAirQualityPct(mq.sensorMv, mqBaselineMv);
            data.airQualityLevel = classifyAirQuality(data.airQualityPct);
        } else {
            ESP_LOGW(TAG_SENS, "Blad odczytu MQ-135");
        }

        g_history.push(data);

        if ((nowUs - lastFlashLogUs) >= FLASH_LOG_INTERVAL_US) {
            lastFlashLogUs = nowUs;
            g_flashLogger.append(data, g_calibration.getLocation());
        }

        if (xQueueSend(g_sensorQueue, &data, pdMS_TO_TICKS(100)) != pdPASS) {
            ESP_LOGW(TAG_SENS, "Kolejka pelna - pominieto probke");
        }

        vTaskDelayUntil(&lastWakeTime, period);
    }
}

void renderScreen(OledDisplay& oled, const SensorData& d) {
    char line[24];
    oled.clear();

    std::snprintf(line, sizeof(line), "192.168.4.1  %" PRIu32 "S", d.uptimeSec);
    oled.drawText(0, 0, line, 1);
    oled.drawHLine(0, 9, OledDisplay::WIDTH);

    if (d.envValid && d.hasPressure) {
        std::snprintf(line, sizeof(line), "T:%.1f C", d.temperatureC);
        oled.drawText(0, 13, line, 2);

        std::snprintf(line, sizeof(line), "H:%.1f %%", d.humidityPct);
        oled.drawText(0, 31, line, 1);

        std::snprintf(line, sizeof(line), "P:%.1f HPA", d.pressureHpa);
        oled.drawText(0, 42, line, 1);
    } else if (d.envValid) {
        std::snprintf(line, sizeof(line), "T:%.1f C", d.temperatureC);
        oled.drawText(0, 16, line, 2);

        std::snprintf(line, sizeof(line), "H:%.1f %%", d.humidityPct);
        oled.drawText(0, 34, line, 2);
    } else {
        oled.drawText(0, 16, "T:--.- C", 2);
        oled.drawText(0, 34, "H:--.- %", 2);
    }

    std::snprintf(line, sizeof(line), "AIR:%s %d%%",
                  airQualityLabel(d.airQualityLevel), d.airQualityPct);
    oled.drawText(0, 54, line, 1);

    oled.flush();
}

void displayTask(void* /*pvParameters*/) {
    auto oled = std::make_unique<OledDisplay>(g_i2cBus, OLED_I2C_ADDR, 0);
    bool oledReady = (oled->init() == ESP_OK);

    if (oledReady) {
        oled->clear();
        oled->drawText(0, 16, "WIFI SOFTAP:", 1);
        oled->drawText(0, 30, "192.168.4.1", 1);
        oled->flush();
    } else {
        ESP_LOGW(TAG_DISP, "OLED niedostepny - kontynuuje z samymi logami");
    }

    SensorData received{};
    while (true) {
        if (xQueueReceive(g_sensorQueue, &received, portMAX_DELAY) == pdPASS) {
            if (received.bmeValid && received.dhtValid) {
                ESP_LOGI(TAG_DISP,
                         "T=%.1f C | H=%.1f %% | P=%.1f hPa | DHT11: T=%.1f C H=%.0f %% | "
                         "AIR=%s (%d%%, %d mV) | heap=%" PRIu32 "B",
                         received.temperatureC,
                         received.humidityPct,
                         received.pressureHpa,
                         received.dhtTemperatureC,
                         received.dhtHumidityPct,
                         airQualityLabel(received.airQualityLevel),
                         received.airQualityPct,
                         received.airQualityMv,
                         esp_get_free_heap_size());
            } else if (received.hasPressure) {
                ESP_LOGI(TAG_DISP,
                         "T=%.1f C | H=%.1f %% | P=%.1f hPa | AIR=%s (%d%%, %d mV) | heap=%" PRIu32 "B",
                         received.temperatureC,
                         received.humidityPct,
                         received.pressureHpa,
                         airQualityLabel(received.airQualityLevel),
                         received.airQualityPct,
                         received.airQualityMv,
                         esp_get_free_heap_size());
            } else {
                ESP_LOGI(TAG_DISP,
                         "T=%.1f C | H=%.1f %% | AIR=%s (%d%%, %d mV) | heap=%" PRIu32 "B",
                         received.temperatureC,
                         received.humidityPct,
                         airQualityLabel(received.airQualityLevel),
                         received.airQualityPct,
                         received.airQualityMv,
                         esp_get_free_heap_size());
            }

            if (oledReady) {
                renderScreen(*oled, received);
            }
        }
    }
}

} // namespace

extern "C" void app_main(void) {
    ESP_LOGI(TAG_MAIN, "Start stacji pogodowej (Etap 6: BME280 + OLED + SPIFFS + Supabase)");

    if (g_i2cBus.init(I2C_SDA_PIN, I2C_SCL_PIN) != ESP_OK) {
        ESP_LOGE(TAG_MAIN, "Blad inicjalizacji magistrali I2C!");
        return;
    }
    if (!g_history.init()) {
        ESP_LOGE(TAG_MAIN, "Blad inicjalizacji bufora historii!");
        return;
    }

    if (WifiAp::start(WIFI_AP_SSID, WIFI_AP_PASS) != ESP_OK) {
        ESP_LOGE(TAG_MAIN, "Blad uruchamiania Wi-Fi SoftAP!");
        return;
    }

    g_calibration.load();

    if (g_flashLogger.init() != ESP_OK) {
        ESP_LOGW(TAG_MAIN, "SPIFFS niedostepny - rejestrator offline wylaczony");
    }

    if (!g_supabaseSync.init()) {
        ESP_LOGE(TAG_MAIN, "Blad inicjalizacji SupabaseSync!");
        return;
    }

    g_webServer = std::make_unique<WebServer>(
        g_history, g_calibration, g_flashLogger, g_supabaseSync);
    if (g_webServer->start() != ESP_OK) {
        ESP_LOGE(TAG_MAIN, "Blad uruchamiania serwera HTTP!");
        return;
    }

    g_sensorQueue = xQueueCreate(5, sizeof(SensorData));
    if (g_sensorQueue == nullptr) {
        ESP_LOGE(TAG_MAIN, "Nie udalo sie utworzyc kolejki!");
        return;
    }

    xTaskCreate(sensorTask, "sensor_task", 6144, nullptr, 5, nullptr);
    xTaskCreate(displayTask, "display_task", 4096, nullptr, 4, nullptr);
}