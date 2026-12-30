#include "web/WifiAp.hpp"

#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"

namespace {

constexpr const char* TAG = "WIFI";
constexpr EventBits_t STA_CONNECTED_BIT = BIT0;
constexpr EventBits_t STA_FAIL_BIT = BIT1;
constexpr int MAX_STA_RETRIES = 3;

EventGroupHandle_t s_wifiEvents = nullptr;
bool s_staWanted = false;
int s_staRetries = 0;

void wifiEventHandler(void* /*arg*/, esp_event_base_t eventBase,
                      int32_t eventId, void* eventData) {
    if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_AP_STACONNECTED) {
        auto* ev = static_cast<wifi_event_ap_staconnected_t*>(eventData);
        ESP_LOGI(TAG, "Polaczono klienta AP " MACSTR " (AID=%d)", MAC2STR(ev->mac), ev->aid);
    } else if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_AP_STADISCONNECTED) {
        auto* ev = static_cast<wifi_event_ap_stadisconnected_t*>(eventData);
        ESP_LOGI(TAG, "Rozlaczono klienta AP " MACSTR " (AID=%d)", MAC2STR(ev->mac), ev->aid);
    } else if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_STA_DISCONNECTED) {
        if (!s_staWanted) {
            return;
        }
        if (s_staRetries < MAX_STA_RETRIES) {
            ++s_staRetries;
            ESP_LOGW(TAG, "Ponawiam polaczenie STA (%d/%d)...", s_staRetries, MAX_STA_RETRIES);
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_wifiEvents, STA_FAIL_BIT);
        }
    } else if (eventBase == IP_EVENT && eventId == IP_EVENT_STA_GOT_IP) {
        auto* ev = static_cast<ip_event_got_ip_t*>(eventData);
        ESP_LOGI(TAG, "STA polaczone! IP: " IPSTR, IP2STR(&ev->ip_info.ip));
        s_staRetries = 0;
        xEventGroupSetBits(s_wifiEvents, STA_CONNECTED_BIT);
    }
}

} // namespace

esp_err_t WifiAp::start(const char* ssid, const char* password) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        return err;
    }

    s_wifiEvents = xEventGroupCreate();
    if (s_wifiEvents == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t initCfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&initCfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifiEventHandler, nullptr, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifiEventHandler, nullptr, nullptr));

    wifi_config_t wifiCfg{};
    std::strncpy(reinterpret_cast<char*>(wifiCfg.ap.ssid), ssid, sizeof(wifiCfg.ap.ssid) - 1);
    wifiCfg.ap.ssid_len = static_cast<uint8_t>(std::strlen(ssid));
    wifiCfg.ap.channel = 1;
    wifiCfg.ap.max_connection = 4;
    wifiCfg.ap.pmf_cfg.required = false;

    if (password != nullptr && std::strlen(password) >= 8) {
        std::strncpy(reinterpret_cast<char*>(wifiCfg.ap.password), password,
                     sizeof(wifiCfg.ap.password) - 1);
        wifiCfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        wifiCfg.ap.authmode = WIFI_AUTH_OPEN;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifiCfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "SoftAP uruchomiony -> SSID: %s | IP: 192.168.4.1", ssid);
    return ESP_OK;
}

esp_err_t WifiAp::connectSta(const char* ssid, const char* password, uint32_t timeoutMs) {
    if (s_wifiEvents == nullptr || ssid == nullptr || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    xEventGroupClearBits(s_wifiEvents, STA_CONNECTED_BIT | STA_FAIL_BIT);
    s_staRetries = 0;
    s_staWanted = true;

    wifi_config_t staCfg{};
    std::strncpy(reinterpret_cast<char*>(staCfg.sta.ssid), ssid, sizeof(staCfg.sta.ssid) - 1);
    if (password != nullptr) {
        std::strncpy(reinterpret_cast<char*>(staCfg.sta.password), password,
                     sizeof(staCfg.sta.password) - 1);
    }
    staCfg.sta.threshold.authmode =
        (password != nullptr && password[0] != '\0') ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        s_staWanted = false;
        return err;
    }
    err = esp_wifi_set_config(WIFI_IF_STA, &staCfg);
    if (err != ESP_OK) {
        disconnectSta();
        return err;
    }

    ESP_LOGI(TAG, "Laczenie z siecia STA: %s ...", ssid);
    err = esp_wifi_connect();
    if (err != ESP_OK) {
        disconnectSta();
        return err;
    }

    const EventBits_t bits = xEventGroupWaitBits(
        s_wifiEvents, STA_CONNECTED_BIT | STA_FAIL_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeoutMs));

    if ((bits & STA_CONNECTED_BIT) != 0) {
        return ESP_OK;
    }

    ESP_LOGE(TAG, "Nie udalo sie polaczyc z siecia %s", ssid);
    disconnectSta();
    return ESP_ERR_TIMEOUT;
}

void WifiAp::disconnectSta() {
    s_staWanted = false;
    esp_wifi_disconnect();
    esp_wifi_set_mode(WIFI_MODE_AP);
    ESP_LOGI(TAG, "Rozlaczono STA - powrot do czystego SoftAP");
}