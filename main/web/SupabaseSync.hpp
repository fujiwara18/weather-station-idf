#pragma once

#include <atomic>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "common/FlashLogger.hpp"

struct SyncStatus {
    bool running = false;
    bool lastOk = true;
    int lastSent = 0;
    std::string message = "Gotowy do synchronizacji.";
};

class SupabaseSync {
public:
    explicit SupabaseSync(FlashLogger& logger);
    ~SupabaseSync();

    SupabaseSync(const SupabaseSync&) = delete;
    SupabaseSync& operator=(const SupabaseSync&) = delete;

    bool init();
    bool startAsync();
    SyncStatus getStatus() const;

private:
    static void taskEntry(void* arg);
    void runSync();
    void setStatus(bool running, bool ok, int sent, const std::string& msg);
    bool postBatch(const std::string& jsonPayload);

    FlashLogger& logger_;
    std::atomic<bool> running_{false};
    SyncStatus status_{};
    mutable SemaphoreHandle_t mutex_ = nullptr;
};