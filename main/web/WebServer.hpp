#pragma once

#include "esp_err.h"
#include "esp_http_server.h"
#include "common/CalibrationStore.hpp"
#include "common/HistoryBuffer.hpp"

class WebServer {
public:
    WebServer(const HistoryBuffer<60>& history, CalibrationStore& calibration);
    ~WebServer();

    WebServer(const WebServer&) = delete;
    WebServer& operator=(const WebServer&) = delete;

    esp_err_t start();
    void stop();

private:
    static esp_err_t handleIndex(httpd_req_t* req);
    static esp_err_t handleData(httpd_req_t* req);
    static esp_err_t handleCalibrate(httpd_req_t* req);

    const HistoryBuffer<60>& history_;
    CalibrationStore& calibration_;
    httpd_handle_t server_ = nullptr;
};