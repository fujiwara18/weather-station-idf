#include "web/WebServer.hpp"

#include <cinttypes>
#include <cstdio>
#include <string>
#include <vector>

#include "esp_log.h"

// Symbole generowane automatycznie przez CMake dla EMBED_TXTFILES "web/index.html"
extern const char index_html_start[] asm("_binary_index_html_start");

namespace {
constexpr const char* TAG = "WEB_SERVER";
}

WebServer::WebServer(const HistoryBuffer<60>& history) : history_(history) {}

WebServer::~WebServer() {
    stop();
}

esp_err_t WebServer::handleIndex(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, index_html_start, HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::handleData(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);

    std::vector<SensorData> samples(60);
    const size_t count = self->history_.copySnapshot(samples.data(), samples.size());

    std::string json;
    json.reserve(5120);

    char buf[220];
    if (count > 0) {
        const SensorData& d = samples[count - 1];
        std::snprintf(
            buf, sizeof(buf),
            "{\"latest\":{\"t\":%.1f,\"h\":%.1f,\"p\":%.1f,\"hasP\":%s,\"valid\":%s,"
            "\"aqPct\":%d,\"aqLabel\":\"%s\",\"aqMv\":%d,\"up\":%" PRIu32 "},\"history\":[",
            d.temperatureC, d.humidityPct, d.pressureHpa,
            d.hasPressure ? "true" : "false",
            d.envValid ? "true" : "false",
            d.airQualityPct, airQualityLabel(d.airQualityLevel), d.airQualityMv, d.uptimeSec);
    } else {
        std::snprintf(
            buf, sizeof(buf),
            "{\"latest\":{\"t\":0,\"h\":0,\"p\":0,\"hasP\":false,\"valid\":false,"
            "\"aqPct\":0,\"aqLabel\":\"BRAK\",\"aqMv\":0,\"up\":0},\"history\":[");
    }
    json += buf;

    for (size_t i = 0; i < count; ++i) {
        const SensorData& s = samples[i];
        std::snprintf(
            buf, sizeof(buf),
            "%s{\"t\":%.1f,\"h\":%.1f,\"p\":%.1f,\"aqPct\":%d,\"up\":%" PRIu32 "}",
            (i > 0) ? "," : "",
            s.temperatureC, s.humidityPct, s.pressureHpa, s.airQualityPct, s.uptimeSec);
        json += buf;
    }
    json += "]}";

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json.c_str(), static_cast<ssize_t>(json.size()));
}

esp_err_t WebServer::start() {
    if (server_ != nullptr) {
        return ESP_OK;
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;

    esp_err_t err = httpd_start(&server_, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Nie udalo sie uruchomic serwera HTTP: %s", esp_err_to_name(err));
        return err;
    }

    const httpd_uri_t indexUri = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = &WebServer::handleIndex,
        .user_ctx = this
    };
    const httpd_uri_t dataUri = {
        .uri = "/api/data",
        .method = HTTP_GET,
        .handler = &WebServer::handleData,
        .user_ctx = this
    };

    httpd_register_uri_handler(server_, &indexUri);
    httpd_register_uri_handler(server_, &dataUri);

    ESP_LOGI(TAG, "Serwer HTTP gotowy -> http://192.168.4.1/");
    return ESP_OK;
}

void WebServer::stop() {
    if (server_ != nullptr) {
        httpd_stop(server_);
        server_ = nullptr;
    }
}