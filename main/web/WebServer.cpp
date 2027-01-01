#include "web/WebServer.hpp"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <sys/time.h>
#include <vector>

#include "esp_log.h"

extern const char index_html_start[] asm("_binary_index_html_start");

namespace {
constexpr const char* TAG = "WEB_SERVER";
constexpr const char* CSV_HEADER =
    "timestamp_utc,location,temp_c,humidity_pct,pressure_hpa,has_pressure,air_quality_pct,mq135_mv,env_valid\n";
}

WebServer::WebServer(const HistoryBuffer<60>& history,
                     CalibrationStore& calibration,
                     FlashLogger& logger,
                     SupabaseSync& sync)
    : history_(history), calibration_(calibration), logger_(logger), sync_(sync) {}

WebServer::~WebServer() {
    stop();
}

bool WebServer::recvBody(httpd_req_t* req, char* buf, size_t bufSize) {
    if (req->content_len <= 0 || static_cast<size_t>(req->content_len) >= bufSize) {
        return false;
    }
    int total = 0;
    while (total < req->content_len) {
        const int r = httpd_req_recv(req, buf + total, req->content_len - total);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) {
                continue;
            }
            return false;
        }
        total += r;
    }
    buf[total] = '\0';
    return true;
}

esp_err_t WebServer::handleIndex(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, index_html_start, HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::handleData(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);

    std::vector<SensorData> samples(60);
    const size_t count = self->history_.copySnapshot(samples.data(), samples.size());
    const int baseMv = self->calibration_.getBaselineMv();
    const bool isCal = self->calibration_.isSaved();
    const std::string loc = self->calibration_.getLocation();
    const FlashStats stats = self->logger_.getStats();
    const SyncStatus syncSt = self->sync_.getStatus();

    const time_t now = std::time(nullptr);
    const bool timeSynced = (now >= 1700000000);

    // Naglowek "latest" ~700 B + do 60 punktow historii po ~110 B kazdy
    // (t,h,p,aqPct,up + dhtValid,dhtT,dhtH) -> jedna alokacja bez realokacji.
    constexpr size_t JSON_HEADER_RESERVE = 768;
    constexpr size_t JSON_POINT_RESERVE = 112;
    std::string json;
    json.reserve(JSON_HEADER_RESERVE + samples.size() * JSON_POINT_RESERVE);

    char buf[768];
    if (count > 0) {
        const SensorData& d = samples[count - 1];
        std::snprintf(
            buf, sizeof(buf),
            "{\"latest\":{\"t\":%.1f,\"h\":%.1f,\"p\":%.1f,\"hasP\":%s,\"valid\":%s,"
            "\"aqPct\":%d,\"aqLabel\":\"%s\",\"aqMv\":%d,\"aqBaseMv\":%d,\"aqCal\":%s,"
            "\"up\":%" PRIu32 ",\"loc\":\"%s\",\"timeSynced\":%s,\"epoch\":%" PRId64 ","
            "\"logCount\":%zu,\"logUsedKb\":%zu,\"logTotalKb\":%zu,"
            "\"syncRunning\":%s,\"syncOk\":%s,\"syncMsg\":\"%s\","
            "\"bmeValid\":%s,\"dhtValid\":%s,\"dhtT\":%.1f,\"dhtH\":%.1f},\"history\":[",
            d.temperatureC, d.humidityPct, d.pressureHpa,
            d.hasPressure ? "true" : "false",
            d.envValid ? "true" : "false",
            d.airQualityPct, airQualityLabel(d.airQualityLevel), d.airQualityMv,
            baseMv, isCal ? "true" : "false", d.uptimeSec,
            loc.c_str(), timeSynced ? "true" : "false", static_cast<int64_t>(now),
            stats.recordCount, stats.usedBytes / 1024, stats.totalBytes / 1024,
            syncSt.running ? "true" : "false",
            syncSt.lastOk ? "true" : "false",
            syncSt.message.c_str(),
            d.bmeValid ? "true" : "false",
            d.dhtValid ? "true" : "false",
            d.dhtTemperatureC, d.dhtHumidityPct);
    } else {
        std::snprintf(
            buf, sizeof(buf),
            "{\"latest\":{\"t\":0,\"h\":0,\"p\":0,\"hasP\":false,\"valid\":false,"
            "\"aqPct\":0,\"aqLabel\":\"BRAK\",\"aqMv\":0,\"aqBaseMv\":%d,\"aqCal\":%s,"
            "\"up\":0,\"loc\":\"%s\",\"timeSynced\":%s,\"epoch\":%" PRId64 ","
            "\"logCount\":%zu,\"logUsedKb\":%zu,\"logTotalKb\":%zu,"
            "\"syncRunning\":%s,\"syncOk\":%s,\"syncMsg\":\"%s\","
            "\"bmeValid\":false,\"dhtValid\":false,\"dhtT\":0,\"dhtH\":0},\"history\":[",
            baseMv, isCal ? "true" : "false",
            loc.c_str(), timeSynced ? "true" : "false", static_cast<int64_t>(now),
            stats.recordCount, stats.usedBytes / 1024, stats.totalBytes / 1024,
            syncSt.running ? "true" : "false",
            syncSt.lastOk ? "true" : "false",
            syncSt.message.c_str());
    }
    json += buf;

    for (size_t i = 0; i < count; ++i) {
        const SensorData& s = samples[i];
        std::snprintf(
            buf, sizeof(buf),
            "%s{\"t\":%.1f,\"h\":%.1f,\"p\":%.1f,\"aqPct\":%d,\"up\":%" PRIu32 ","
            "\"dhtValid\":%s,\"dhtT\":%.1f,\"dhtH\":%.1f}",
            (i > 0) ? "," : "",
            s.temperatureC, s.humidityPct, s.pressureHpa, s.airQualityPct, s.uptimeSec,
            s.dhtValid ? "true" : "false", s.dhtTemperatureC, s.dhtHumidityPct);
        json += buf;
    }
    json += "]}";

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json.c_str(), static_cast<ssize_t>(json.size()));
}

esp_err_t WebServer::handleCalibrate(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);
    httpd_resp_set_type(req, "application/json");

    char body[33] = {};
    if (!recvBody(req, body, sizeof(body)) || std::strcmp(body, "zapisz") != 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Wpisz dokladnie slowo: zapisz\"}");
    }

    SensorData latest{};
    if (self->history_.copySnapshot(&latest, 1) == 0 ||
        latest.airQualityMv < CalibrationStore::MIN_VALID_MV) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Brak poprawnego odczytu MQ-135\"}");
    }

    if (self->calibration_.saveBaselineMv(latest.airQualityMv) != ESP_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Blad zapisu do NVS\"}");
    }

    char resp[96];
    std::snprintf(resp, sizeof(resp), "{\"ok\":true,\"baselineMv\":%d}", latest.airQualityMv);
    return httpd_resp_sendstr(req, resp);
}

esp_err_t WebServer::handleTime(httpd_req_t* req) {
    httpd_resp_set_type(req, "application/json");

    char body[32] = {};
    if (!recvBody(req, body, sizeof(body))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Niepoprawny czas\"}");
    }

    const int64_t epochSec = std::strtoll(body, nullptr, 10);
    if (epochSec < 1700000000LL || epochSec > 4102444800LL) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Czas spoza zakresu\"}");
    }

    timeval tv{};
    tv.tv_sec = static_cast<time_t>(epochSec);
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);

    ESP_LOGI(TAG, "Zsynchronizowano zegar ESP32 z przegladarki: %" PRId64, epochSec);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

esp_err_t WebServer::handleLocation(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);
    httpd_resp_set_type(req, "application/json");

    char body[65] = {};
    if (!recvBody(req, body, sizeof(body))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Pusta lub za dluga nazwa\"}");
    }

    if (self->calibration_.saveLocation(body) != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Nie udalo sie zapisac lokalizacji\"}");
    }

    const std::string saved = self->calibration_.getLocation();
    std::string resp = "{\"ok\":true,\"location\":\"" + saved + "\"}";
    return httpd_resp_send(req, resp.c_str(), static_cast<ssize_t>(resp.size()));
}

esp_err_t WebServer::handleLogNow(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);
    httpd_resp_set_type(req, "application/json");

    SensorData latest{};
    if (self->history_.copySnapshot(&latest, 1) == 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Brak pomiaru do zapisania\"}");
    }

    const std::string loc = self->calibration_.getLocation();
    if (self->logger_.append(latest, loc) != ESP_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Blad zapisu w pamieci Flash\"}");
    }

    const FlashStats stats = self->logger_.getStats();
    char resp[96];
    std::snprintf(resp, sizeof(resp), "{\"ok\":true,\"logCount\":%zu}", stats.recordCount);
    return httpd_resp_sendstr(req, resp);
}

esp_err_t WebServer::handleExportCsv(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);

    httpd_resp_set_type(req, "text/csv; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Disposition",
                       "attachment; filename=\"stacja_pomiary.csv\"");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    if (httpd_resp_send_chunk(req, CSV_HEADER, std::strlen(CSV_HEADER)) != ESP_OK) {
        return ESP_FAIL;
    }

    auto writer = [](const char* data, size_t len, void* ctx) -> bool {
        auto* r = static_cast<httpd_req_t*>(ctx);
        return httpd_resp_send_chunk(r, data, static_cast<ssize_t>(len)) == ESP_OK;
    };

    esp_err_t err = self->logger_.streamFile(writer, req);
    httpd_resp_send_chunk(req, nullptr, 0);
    return err;
}

esp_err_t WebServer::handleSync(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);
    httpd_resp_set_type(req, "application/json");

    if (self->logger_.getStats().recordCount == 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Brak rekordow w Flash do wyslania\"}");
    }

    if (!self->sync_.startAsync()) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Synchronizacja juz trwa\"}");
    }

    return httpd_resp_sendstr(req, "{\"ok\":true,\"msg\":\"Rozpoczeto wysylke do Supabase...\"}");
}

esp_err_t WebServer::start() {
    if (server_ != nullptr) {
        return ESP_OK;
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 12;

    esp_err_t err = httpd_start(&server_, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Nie udalo sie uruchomic serwera HTTP: %s", esp_err_to_name(err));
        return err;
    }

    const httpd_uri_t uris[] = {
        { "/",              HTTP_GET,  &WebServer::handleIndex,     this },
        { "/api/data",      HTTP_GET,  &WebServer::handleData,      this },
        { "/api/calibrate", HTTP_POST, &WebServer::handleCalibrate, this },
        { "/api/time",      HTTP_POST, &WebServer::handleTime,      this },
        { "/api/location",  HTTP_POST, &WebServer::handleLocation,  this },
        { "/api/log-now",   HTTP_POST, &WebServer::handleLogNow,    this },
        { "/api/logs.csv",  HTTP_GET,  &WebServer::handleExportCsv, this },
        { "/api/sync",      HTTP_POST, &WebServer::handleSync,      this },
    };

    for (const auto& uri : uris) {
        httpd_register_uri_handler(server_, &uri);
    }

    ESP_LOGI(TAG, "Serwer HTTP gotowy -> http://192.168.4.1/");
    return ESP_OK;
}

void WebServer::stop() {
    if (server_ != nullptr) {
        httpd_stop(server_);
        server_ = nullptr;
    }
}