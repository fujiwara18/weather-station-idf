#pragma once

#include "esp_err.h"
#include "esp_http_server.h"
#include "common/CalibrationStore.hpp"
#include "common/FlashLogger.hpp"
#include "common/HistoryBuffer.hpp"
#include "web/SupabaseSync.hpp"

class WebServer {
public:
    WebServer(const HistoryBuffer<60>& history,
              CalibrationStore& calibration,
              FlashLogger& logger,
              SupabaseSync& sync);
    ~WebServer();

    WebServer(const WebServer&) = delete;
    WebServer& operator=(const WebServer&) = delete;

    esp_err_t start();
    void stop();

private:
    static bool recvBody(httpd_req_t* req, char* buf, size_t bufSize);
    static esp_err_t handleIndex(httpd_req_t* req);
    static esp_err_t handleData(httpd_req_t* req);
    static esp_err_t handleCalibrate(httpd_req_t* req);
    static esp_err_t handleTime(httpd_req_t* req);
    static esp_err_t handleLocation(httpd_req_t* req);
    static esp_err_t handleLogNow(httpd_req_t* req);
    static esp_err_t handleExportCsv(httpd_req_t* req);
    static esp_err_t handleSync(httpd_req_t* req);

    const HistoryBuffer<60>& history_;
    CalibrationStore& calibration_;
    FlashLogger& logger_;
    SupabaseSync& sync_;
    httpd_handle_t server_ = nullptr;
};