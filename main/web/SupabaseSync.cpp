#include "web/SupabaseSync.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/task.h"

#include "web/Secrets.hpp"
#include "web/WifiAp.hpp"

namespace {

constexpr const char* TAG = "SUPABASE";
constexpr size_t BATCH_SIZE = 25;

bool csvLineToJson(const std::string& line, std::string& outObj) {
    // Format CSV: epoch,location,temp,hum,press,hasP,aqPct,aqMv,envValid
    std::vector<std::string> cols;
    cols.reserve(9);

    size_t start = 0;
    while (start <= line.size()) {
        size_t comma = line.find(',', start);
        if (comma == std::string::npos) {
            cols.push_back(line.substr(start));
            break;
        }
        cols.push_back(line.substr(start, comma - start));
        start = comma + 1;
    }

    if (cols.size() < 9) {
        return false;
    }

    const int64_t epoch = std::strtoll(cols[0].c_str(), nullptr, 10);
    std::string recordedAt = "null";
    if (epoch >= 1700000000LL) {
        const time_t t = static_cast<time_t>(epoch);
        struct tm utc{};
        gmtime_r(&t, &utc);
        char iso[32];
        if (std::strftime(iso, sizeof(iso), "\"%Y-%m-%dT%H:%M:%SZ\"", &utc) > 0) {
            recordedAt = iso;
        }
    }

    const float tempC = std::strtof(cols[2].c_str(), nullptr);
    const float humPct = std::strtof(cols[3].c_str(), nullptr);
    const float pressHpa = std::strtof(cols[4].c_str(), nullptr);
    const bool hasP = (std::atoi(cols[5].c_str()) != 0);
    const int aqPct = std::atoi(cols[6].c_str());
    const int aqMv = std::atoi(cols[7].c_str());
    const bool envValid = (std::atoi(cols[8].c_str()) != 0);

    char buf[320];
    std::snprintf(
        buf, sizeof(buf),
        "{\"recorded_at\":%s,\"location\":\"%s\",\"temp_c\":%.1f,\"humidity_pct\":%.1f,"
        "\"pressure_hpa\":%.1f,\"has_pressure\":%s,\"air_quality_pct\":%d,"
        "\"mq135_mv\":%d,\"env_valid\":%s}",
        recordedAt.c_str(),
        cols[1].c_str(),
        tempC,
        humPct,
        pressHpa,
        hasP ? "true" : "false",
        aqPct,
        aqMv,
        envValid ? "true" : "false");

    outObj = buf;
    return true;
}

} // namespace

SupabaseSync::SupabaseSync(FlashLogger& logger) : logger_(logger) {}

SupabaseSync::~SupabaseSync() {
    if (mutex_ != nullptr) {
        vSemaphoreDelete(mutex_);
        mutex_ = nullptr;
    }
}

bool SupabaseSync::init() {
    if (mutex_ == nullptr) {
        mutex_ = xSemaphoreCreateMutex();
    }
    return mutex_ != nullptr;
}

void SupabaseSync::setStatus(bool running, bool ok, int sent, const std::string& msg) {
    if (mutex_ == nullptr || xSemaphoreTake(mutex_, portMAX_DELAY) != pdTRUE) {
        return;
    }
    status_.running = running;
    status_.lastOk = ok;
    status_.lastSent = sent;
    status_.message = msg;
    xSemaphoreGive(mutex_);
}

SyncStatus SupabaseSync::getStatus() const {
    SyncStatus copy{};
    if (mutex_ == nullptr || xSemaphoreTake(mutex_, pdMS_TO_TICKS(200)) != pdTRUE) {
        copy.running = running_.load();
        return copy;
    }
    copy = status_;
    xSemaphoreGive(mutex_);
    return copy;
}

bool SupabaseSync::startAsync() {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
        return false; // juz trwa synchronizacja
    }

    setStatus(true, true, 0, "Uruchamianie synchronizacji...");

    const BaseType_t created = xTaskCreate(
        &SupabaseSync::taskEntry, "supabase_sync", 10240, this, 3, nullptr);
    if (created != pdPASS) {
        running_.store(false);
        setStatus(false, false, 0, "Brak pamieci na task synchronizacji.");
        return false;
    }
    return true;
}

void SupabaseSync::taskEntry(void* arg) {
    auto* self = static_cast<SupabaseSync*>(arg);
    self->runSync();
    self->running_.store(false);
    vTaskDelete(nullptr);
}

bool SupabaseSync::postBatch(const std::string& jsonPayload) {
    std::string url = std::string(secrets::SUPABASE_URL) + "/rest/v1/measurements";

    esp_http_client_config_t cfg{};
    cfg.url = url.c_str();
    cfg.method = HTTP_METHOD_POST;
    cfg.timeout_ms = 15000;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == nullptr) {
        ESP_LOGE(TAG, "Nie udalo sie utworzyc klienta HTTP");
        return false;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Prefer", "return=minimal");
    esp_http_client_set_header(client, "apikey", secrets::SUPABASE_API_KEY);
    if (std::strncmp(secrets::SUPABASE_API_KEY, "eyJ", 3) == 0) {
        std::string auth = std::string("Bearer ") + secrets::SUPABASE_API_KEY;
        esp_http_client_set_header(client, "Authorization", auth.c_str());
    }
    esp_http_client_set_header(client, "x-device-key", secrets::SUPABASE_DEVICE_KEY);
    esp_http_client_set_post_field(client, jsonPayload.c_str(),
                                   static_cast<int>(jsonPayload.size()));

    esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Blad HTTPS: %s", esp_err_to_name(err));
        return false;
    }
    if (status < 200 || status >= 300) {
        ESP_LOGE(TAG, "Supabase odrzucilo paczke (HTTP %d)", status);
        return false;
    }

    ESP_LOGI(TAG, "Wyslano paczke do Supabase (HTTP %d, %zu B)", status, jsonPayload.size());
    return true;
}

void SupabaseSync::runSync() {
    if (std::strstr(secrets::SUPABASE_URL, "TWOJ-PROJEKT") != nullptr ||
        std::strstr(secrets::WIFI_STA_SSID, "NAZWA_TWOJEGO") != nullptr) {
        setStatus(false, false, 0, "Uzupelnij dane Wi-Fi i Supabase w Secrets.hpp.");
        return;
    }

    if (!logger_.beginSync()) {
        setStatus(false, true, 0, "Brak nowych rekordow do wyslania.");
        return;
    }

    setStatus(true, true, 0, std::string("Laczenie z Wi-Fi: ") + secrets::WIFI_STA_SSID + "...");
    if (WifiAp::connectSta(secrets::WIFI_STA_SSID, secrets::WIFI_STA_PASS, 15000) != ESP_OK) {
        setStatus(false, false, 0, "Nie udalo sie polaczyc z Wi-Fi (sprawdz hotspot 2.4 GHz).");
        return;
    }

    setStatus(true, true, 0, "Wysylanie rekordow do Supabase...");

    FILE* f = std::fopen(FlashLogger::SYNC_FILE_PATH, "r");
    if (f == nullptr) {
        WifiAp::disconnectSta();
        setStatus(false, false, 0, "Nie mozna otworzyc pliku sync.csv.");
        return;
    }

    std::string batch = "[";
    size_t inBatch = 0;
    int totalSent = 0;
    bool allOk = true;

    char raw[256];
    while (std::fgets(raw, sizeof(raw), f) != nullptr) {
        std::string line(raw);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }

        std::string obj;
        if (!csvLineToJson(line, obj)) {
            continue;
        }

        if (inBatch > 0) {
            batch += ',';
        }
        batch += obj;
        ++inBatch;

        if (inBatch >= BATCH_SIZE) {
            batch += ']';
            if (!postBatch(batch)) {
                allOk = false;
                break;
            }
            totalSent += static_cast<int>(inBatch);
            batch = "[";
            inBatch = 0;
        }
    }

    std::fclose(f);

    if (allOk && inBatch > 0) {
        batch += ']';
        if (postBatch(batch)) {
            totalSent += static_cast<int>(inBatch);
        } else {
            allOk = false;
        }
    }

    WifiAp::disconnectSta();

    if (allOk) {
        logger_.completeSync();
        char msg[96];
        std::snprintf(msg, sizeof(msg),
                      "Wyslano %d rekordow do Supabase i wyczyszczono bufor.", totalSent);
        setStatus(false, true, totalSent, msg);
    } else {
        setStatus(false, false, totalSent,
                  "Blad wysylki do Supabase (dane zachowane w Flash - sprobuj ponownie).");
    }
}