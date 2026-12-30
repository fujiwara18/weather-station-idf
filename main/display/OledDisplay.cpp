#include "display/OledDisplay.hpp"

#include <cctype>
#include <cstring>

#include "esp_log.h"

namespace {

constexpr const char* TAG = "OLED";

using Glyph5x7 = std::array<uint8_t, 7>;

Glyph5x7 getGlyph(char rawChar) {
    const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(rawChar)));
    switch (c) {
        case '0': return {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110};
        case '1': return {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110};
        case '2': return {0b01110, 0b10001, 0b00001, 0b00110, 0b01000, 0b10000, 0b11111};
        case '3': return {0b11110, 0b00001, 0b00001, 0b01110, 0b00001, 0b00001, 0b11110};
        case '4': return {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010};
        case '5': return {0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110};
        case '6': return {0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110};
        case '7': return {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000};
        case '8': return {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110};
        case '9': return {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100};

        case 'A': return {0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001};
        case 'B': return {0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110};
        case 'C': return {0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110};
        case 'D': return {0b11100, 0b10010, 0b10001, 0b10001, 0b10001, 0b10010, 0b11100};
        case 'E': return {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111};
        case 'F': return {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b10000};
        case 'G': return {0b01110, 0b10001, 0b10000, 0b10111, 0b10001, 0b10001, 0b01110};
        case 'H': return {0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001};
        case 'I': return {0b01110, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110};
        case 'J': return {0b00111, 0b00010, 0b00010, 0b00010, 0b10010, 0b10010, 0b01100};
        case 'K': return {0b10001, 0b10010, 0b10100, 0b11000, 0b10100, 0b10010, 0b10001};
        case 'L': return {0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111};
        case 'M': return {0b10001, 0b11011, 0b10101, 0b10101, 0b10001, 0b10001, 0b10001};
        case 'N': return {0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001, 0b10001};
        case 'O': return {0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110};
        case 'P': return {0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000};
        case 'Q': return {0b01110, 0b10001, 0b10001, 0b10001, 0b10101, 0b10010, 0b01101};
        case 'R': return {0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001};
        case 'S': return {0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110};
        case 'T': return {0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100};
        case 'U': return {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110};
        case 'V': return {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01010, 0b00100};
        case 'W': return {0b10001, 0b10001, 0b10001, 0b10101, 0b10101, 0b11011, 0b10001};
        case 'X': return {0b10001, 0b10001, 0b01010, 0b00100, 0b01010, 0b10001, 0b10001};
        case 'Y': return {0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100, 0b00100};
        case 'Z': return {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b11111};

        case '.': return {0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b01100, 0b01100};
        case ':': return {0b00000, 0b00100, 0b00100, 0b00000, 0b00100, 0b00100, 0b00000};
        case '-': return {0b00000, 0b00000, 0b00000, 0b11111, 0b00000, 0b00000, 0b00000};
        case '/': return {0b00001, 0b00010, 0b00010, 0b00100, 0b01000, 0b01000, 0b10000};
        case '%': return {0b11001, 0b11010, 0b00010, 0b00100, 0b01000, 0b01011, 0b10011};
        case '(': return {0b00010, 0b00100, 0b01000, 0b01000, 0b01000, 0b00100, 0b00010};
        case ')': return {0b01000, 0b00100, 0b00010, 0b00010, 0b00010, 0b00100, 0b01000};
        default:  return {0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b00000};
    }
}

} // namespace

OledDisplay::OledDisplay(I2cBus& bus, uint8_t address, uint8_t colOffset)
    : bus_(bus), address_(address), colOffset_(colOffset) {}

OledDisplay::~OledDisplay() {
    if (devHandle_ != nullptr) {
        i2c_master_bus_rm_device(devHandle_);
        devHandle_ = nullptr;
    }
}

esp_err_t OledDisplay::sendCommands(const uint8_t* cmds, size_t len) {
    if (devHandle_ == nullptr || len == 0 || len > 31) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t packet[32];
    packet[0] = 0x00; // bajt sterujący: tryb komend SSD1306
    std::memcpy(&packet[1], cmds, len);
    return i2c_master_transmit(devHandle_, packet, len + 1, 100);
}

esp_err_t OledDisplay::init() {
    {
        I2cBus::Lock lock(bus_);
        if (!lock.isLocked()) {
            return ESP_ERR_TIMEOUT;
        }

        if (!bus_.probe(address_)) {
            ESP_LOGE(TAG, "Brak odpowiedzi OLED pod adresem 0x%02X", address_);
            return ESP_ERR_NOT_FOUND;
        }

        i2c_device_config_t devCfg{};
        devCfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        devCfg.device_address = address_;
        devCfg.scl_speed_hz = 400000;

        esp_err_t err = i2c_master_bus_add_device(bus_.handle(), &devCfg, &devHandle_);
        if (err != ESP_OK) {
            return err;
        }

        const uint8_t initSeq[] = {
            0xAE,       // Display OFF
            0xD5, 0x80, // Clock divide ratio
            0xA8, 0x3F, // Multiplex 64
            0xD3, 0x00, // Display offset = 0
            0x40,       // Start line = 0
            0x8D, 0x14, // Charge pump ON
            0x20, 0x02, // Page addressing mode (działa na SSD1306 i SH1106)
            0xA1,       // Segment remap
            0xC8,       // COM scan direction
            0xDA, 0x12, // COM pins (128x64)
            0x81, 0xCF, // Contrast
            0xD9, 0xF1, // Pre-charge
            0xDB, 0x40, // VCOMH deselect
            0xA4,       // Resume RAM display
            0xA6,       // Normal (nie odwrócone) kolory
            0x2E,       // Wyłącz przewijanie
            0xAF        // Display ON
        };

        err = sendCommands(initSeq, sizeof(initSeq));
        if (err != ESP_OK) {
            return err;
        }
    }

    clear();
    ESP_LOGI(TAG, "OLED zainicjalizowany pod adresem 0x%02X", address_);
    return flush();
}

void OledDisplay::clear() {
    framebuffer_.fill(0);
}

void OledDisplay::setPixel(int x, int y, bool on) {
    if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT) {
        return;
    }
    const size_t idx = static_cast<size_t>(x) + static_cast<size_t>(y / 8) * WIDTH;
    const uint8_t mask = static_cast<uint8_t>(1U << (y % 8));
    if (on) {
        framebuffer_[idx] |= mask;
    } else {
        framebuffer_[idx] &= static_cast<uint8_t>(~mask);
    }
}

void OledDisplay::drawHLine(int x, int y, int length) {
    for (int i = 0; i < length; ++i) {
        setPixel(x + i, y, true);
    }
}

void OledDisplay::drawChar(int x, int y, char ch, int scale) {
    const Glyph5x7 glyph = getGlyph(ch);
    for (int row = 0; row < 7; ++row) {
        const uint8_t bits = glyph[row];
        for (int col = 0; col < 5; ++col) {
            if ((bits & (1U << (4 - col))) != 0) {
                for (int sy = 0; sy < scale; ++sy) {
                    for (int sx = 0; sx < scale; ++sx) {
                        setPixel(x + col * scale + sx, y + row * scale + sy, true);
                    }
                }
            }
        }
    }
}

void OledDisplay::drawText(int x, int y, const char* text, int scale) {
    int cursorX = x;
    while (text != nullptr && *text != '\0') {
        drawChar(cursorX, y, *text, scale);
        cursorX += 6 * scale;
        ++text;
    }
}

esp_err_t OledDisplay::flush() {
    if (devHandle_ == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }

    I2cBus::Lock lock(bus_);
    if (!lock.isLocked()) {
        return ESP_ERR_TIMEOUT;
    }

    uint8_t pagePkt[WIDTH + 1];
    pagePkt[0] = 0x40; // bajt sterujący: dane pikseli GDDRAM

    for (uint8_t page = 0; page < (HEIGHT / 8); ++page) {
        const uint8_t posCmds[3] = {
            static_cast<uint8_t>(0xB0U | page),
            static_cast<uint8_t>(0x00U | (colOffset_ & 0x0FU)),
            static_cast<uint8_t>(0x10U | ((colOffset_ >> 4) & 0x0FU))
        };
        esp_err_t err = sendCommands(posCmds, sizeof(posCmds));
        if (err != ESP_OK) {
            return err;
        }

        std::memcpy(&pagePkt[1], &framebuffer_[static_cast<size_t>(page) * WIDTH], WIDTH);
        err = i2c_master_transmit(devHandle_, pagePkt, sizeof(pagePkt), 100);
        if (err != ESP_OK) {
            return err;
        }
    }

    return ESP_OK;
}