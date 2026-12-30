#pragma once

#include <array>
#include <cstdint>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "common/I2cBus.hpp"

class OledDisplay {
public:
    static constexpr int WIDTH = 128;
    static constexpr int HEIGHT = 64;

    explicit OledDisplay(I2cBus& bus, uint8_t address = 0x3C, uint8_t colOffset = 0);
    ~OledDisplay();

    OledDisplay(const OledDisplay&) = delete;
    OledDisplay& operator=(const OledDisplay&) = delete;

    esp_err_t init();
    void clear();
    void setPixel(int x, int y, bool on = true);
    void drawHLine(int x, int y, int length);
    void drawChar(int x, int y, char ch, int scale = 1);
    void drawText(int x, int y, const char* text, int scale = 1);
    esp_err_t flush();

private:
    esp_err_t sendCommands(const uint8_t* cmds, size_t len);

    I2cBus& bus_;
    uint8_t address_;
    uint8_t colOffset_;
    i2c_master_dev_handle_t devHandle_ = nullptr;
    std::array<uint8_t, WIDTH * (HEIGHT / 8)> framebuffer_{};
};