#include <cinttypes>
#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "common/Types.hpp"

namespace {

constexpr const char* TAG_MAIN = "APP";
constexpr const char* TAG_SENS = "SENSOR_TASK";
constexpr const char* TAG_CONS = "DISPLAY_TASK";

QueueHandle_t g_sensorQueue = nullptr;

// Producent: symuluje odczyt czujników dokładnie co 2000 ms
void sensorTask(void* /*pvParameters*/) {
    TickType_t lastWakeTime = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(2000);

    float fakeTemp = 21.5f;

    while (true) {
        SensorData data{};
        data.temperatureC = fakeTemp;
        data.humidityPct = 45.0f;
        data.hasPressure = false;
        data.airQualityRaw = 350;
        data.uptimeSec = static_cast<uint32_t>(esp_timer_get_time() / 1'000'000ULL);

        fakeTemp += 0.1f;
        if (fakeTemp > 25.0f) {
            fakeTemp = 21.5f;
        }

        // Wysyłamy kopię struktury do kolejki (czekamy maks. 100 ms, gdyby była pełna)
        if (xQueueSend(g_sensorQueue, &data, pdMS_TO_TICKS(100)) != pdPASS) {
            ESP_LOGW(TAG_SENS, "Kolejka pelna - pominieto probke");
        } else {
            ESP_LOGI(TAG_SENS, "[Core %d] Wyslano pomiar (uptime=%" PRIu32 " s)",
                     xPortGetCoreID(), data.uptimeSec);
        }

        // Utrzymuje stały okres niezależnie od tego, ile trwał sam pomiar
        vTaskDelayUntil(&lastWakeTime, period);
    }
}

// Konsument: śpi z zerowym zużyciem CPU, dopóki w kolejce nie pojawi się pomiar
void consumerTask(void* /*pvParameters*/) {
    SensorData received{};

    while (true) {
        if (xQueueReceive(g_sensorQueue, &received, portMAX_DELAY) == pdPASS) {
            ESP_LOGI(TAG_CONS,
                     "[Core %d] Odebrano -> T=%.1f C | H=%.1f %% | AQ=%d | FreeHeap=%" PRIu32 " B",
                     xPortGetCoreID(),
                     received.temperatureC,
                     received.humidityPct,
                     received.airQualityRaw,
                     esp_get_free_heap_size());
        }
    }
}

} // namespace

// ESP-IDF szuka punktu startowego o nazwie C (bez name manglingu z C++)
extern "C" void app_main(void) {
    ESP_LOGI(TAG_MAIN, "Start stacji pogodowej (Etap 1: FreeRTOS + Queue)");

    g_sensorQueue = xQueueCreate(5, sizeof(SensorData));
    if (g_sensorQueue == nullptr) {
        ESP_LOGE(TAG_MAIN, "Nie udalo sie utworzyc kolejki!");
        return;
    }

    // Rozmiar stosu w ESP-IDF podaje się w BAJTACH (4096 B to bezpieczny zapas pod logi)
    xTaskCreate(sensorTask, "sensor_task", 4096, nullptr, 5, nullptr);
    xTaskCreate(consumerTask, "consumer_task", 4096, nullptr, 4, nullptr);
}