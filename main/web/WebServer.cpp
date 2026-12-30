#include "web/WebServer.hpp"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "esp_log.h"

extern const char index_html_start[] asm("_binary_index_html_start");

namespace {
constexpr const char* TAG = "WEB_SERVER";
}

WebServer::WebServer(const HistoryBuffer<60>& history, CalibrationStore& calibration)
    : history_(history), calibration_(calibration) {}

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
    const int baseMv = self->calibration_.getBaselineMv();
    const bool isCal = self->calibration_.isSaved();

    std::string json;
    json.reserve(5120);

    char buf[260];
    if (count > 0) {
        const SensorData& d = samples[count - 1];
        std::snprintf(
            buf, sizeof(buf),
            "{\"latest\":{\"t\":%.1f,\"h\":%.1f,\"p\":%.1f,\"hasP\":%s,\"valid\":%s,"
            "\"aqPct\":%d,\"aqLabel\":\"%s\",\"aqMv\":%d,\"aqBaseMv\":%d,\"aqCal\":%s,"
            "\"up\":%" PRIu32 "},\"history\":[",
            d.temperatureC, d.humidityPct, d.pressureHpa,
            d.hasPressure ? "true" : "false",
            d.envValid ? "true" : "false",
            d.airQualityPct, airQualityLabel(d.airQualityLevel), d.airQualityMv,
            baseMv, isCal ? "true" : "false", d.uptimeSec);
    } else {
        std::snprintf(
            buf, sizeof(buf),
            "{\"latest\":{\"t\":0,\"h\":0,\"p\":0,\"hasP\":false,\"valid\":false,"
            "\"aqPct\":0,\"aqLabel\":\"BRAK\",\"aqMv\":0,\"aqBaseMv\":%d,\"aqCal\":%s,"
            "\"up\":0},\"history\":[",
            baseMv, isCal ? "true" : "false");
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

esp_err_t WebServer::handleCalibrate(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);
    httpd_resp_set_type(req, "application/json");

    if (req->content_len <= 0 || req->content_len > 32) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Wymagane potwierdzenie: zapisz\"}");
    }

    char body[33] = {};
    int total = 0;
    while (total < req->content_len) {
        const int r = httpd_req_recv(req, body + total, req->content_len - total);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) {
                continue;
            }
            httpd_resp_set_status(req, "400 Bad Request");
            return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Blad odczytu zadania\"}");
        }
        total += r;
    }
    body[total] = '\0';

    if (std::strcmp(body, "zapisz") != 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Wpisz dokladnie slowo: zapisz\"}");
    }

    SensorData latest{};
    if (self->history_.copySnapshot(&latest, 1) == 0 ||
        latest.airQualityMv < CalibrationStore::MIN_VALID_MV) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Brak poprawnego odczytu MQ-135\"}");
    }

    esp_err_t err = self->calibration_.saveBaselineMv(latest.airQualityMv);
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"Blad zapisu do pamieci NVS\"}");
    }

    char resp[96];
    std::snprintf(resp, sizeof(resp), "{\"ok\":true,\"baselineMv\":%d}", latest.airQualityMv);
    return httpd_resp_sendstr(req, resp);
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
    const httpd_uri_t calUri = {
        .uri = "/api/calibrate",
        .method = HTTP_POST,
        .handler = &WebServer::handleCalibrate,
        .user_ctx = this
    };

    httpd_register_uri_handler(server_, &indexUri);
    httpd_register_uri_handler(server_, &dataUri);
    httpd_register_uri_handler(server_, &calUri);

    ESP_LOGI(TAG, "Serwer HTTP gotowy -> http://192.168.4.1/");
    return ESP_OK;
}

void WebServer::stop() {
    if (server_ != nullptr) {
        httpd_stop(server_);
        server_ = nullptr;
    }
}