#include "web/WifiAp.hpp"

#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

namespace {

constexpr const char* TAG = "WIFI_AP";

void wifiEventHandler(void* /*arg*/, esp_event_base_t /*eventBase*/,
                      int32_t eventId, void* eventData) {
    if (eventId == WIFI_EVENT_AP_STACONNECTED) {
        auto* ev = static_cast<wifi_event_ap_staconnected_t*>(eventData);
        ESP_LOGI(TAG, "Polaczono klienta " MACSTR " (AID=%d)", MAC2STR(ev->mac), ev->aid);
    } else if (eventId == WIFI_EVENT_AP_STADISCONNECTED) {
        auto* ev = static_cast<wifi_event_ap_stadisconnected_t*>(eventData);
        ESP_LOGI(TAG, "Rozlaczono klienta " MACSTR " (AID=%d)", MAC2STR(ev->mac), ev->aid);
    }
}

} // namespace

esp_err_t WifiAp::start(const char* ssid, const char* password) {
    // Sterownik Wi-Fi wymaga zainicjalizowanej partycji NVS na dane kalibracyjne radia
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        return err;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t initCfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&initCfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifiEventHandler, nullptr, nullptr));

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