#pragma once

#include <Arduino.h>

// Board: Waveshare ESP32-S3-RLCD-4.2 (ESP32-S3-WROOM-1-N16R8).
// Pin numbers come from the board schematic and the hardware-tested examples.
namespace cfg {

constexpr const char* kFirmwareVersion = "0.8.1";
constexpr size_t kOtaUrlMax = 384;

constexpr int kScreenW = 400;
constexpr int kScreenH = 300;
constexpr int kFrameBytes = kScreenW * kScreenH / 8;

// ST7305 on SPI3.
constexpr int kLcdSck = 11;
constexpr int kLcdMosi = 12;
constexpr int kLcdCs = 40;
constexpr int kLcdDc = 5;
constexpr int kLcdRst = 41;
constexpr int kLcdTe = 6;
constexpr int kLcdSpiHz = 10 * 1000 * 1000;

// Shared I2C bus: PCF85063(0x51), SHTC3(0x70), ES8311(0x18), ES7210(0x40).
// Audio codecs are deliberately not initialised in this project.
constexpr int kI2cSda = 13;
constexpr int kI2cScl = 14;
constexpr uint8_t kRtcAddress = 0x51;
constexpr uint8_t kShtc3Address = 0x70;

// User controls (active low, internal pull-ups).
constexpr int kBootPin = 0;
constexpr int kKeyPin = 18;
constexpr uint32_t kDebounceMs = 35;
constexpr uint32_t kLongPressMs = 1200;

// Battery divider and ADC1 channel 3.
constexpr int kBatteryAdcPin = 4;
constexpr float kBatteryDivider = 3.0f;

// A leftover RTC RAM value from earlier test sketches is not a trustworthy wall clock.
// Firmware built in 2026 or later may show RTC time only if it is not older than this year.
constexpr int kMinPlausibleYear = 2026;

constexpr uint32_t kEnvironmentPeriodMs = 5000;
constexpr uint32_t kEnvironmentLogPeriodMs = 30000;
constexpr uint32_t kBatteryPeriodMs = 15000;
constexpr uint32_t kIdleFrameDelayMs = 20;

} // namespace cfg
