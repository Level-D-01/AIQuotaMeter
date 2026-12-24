#pragma once

#include <Arduino.h>
#include <SensorPCF85063.hpp>
#include <driver/i2c_master.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_adc/adc_cali.h>

struct RtcTime {
  uint16_t year = 0;
  uint8_t month = 0, day = 0, weekday = 0;
  uint8_t hour = 0, minute = 0, second = 0;
};

// All local peripherals used by the foundation. Audio is intentionally absent.
class Board {
 public:
  bool begin();
  bool readRtcUtc(RtcTime& out);
  bool writeRtcUtc(time_t epoch);
  bool readEnvironment(float& tempC, float& humidityRh);
  bool readBattery(float& voltage, int& percent);

  // Callback used by SensorPCF85063 (ESP-IDF I2C master API).
  bool rtcIo(uint8_t address, uint8_t reg, uint8_t* buf, size_t len, bool writeReg, bool isWrite);

  bool rtcOk() const { return rtc_ok_; }
  bool shtc3Ok() const { return sht_ok_; }
  bool adcOk() const { return adc_ != nullptr; }
  // Shared I2C master bus handle for output-only ES8311 alert audio.
  i2c_master_bus_handle_t i2cBusHandle() const { return i2c_; }
  const char* lastRtcError() const { return rtc_error_; }

 private:
  i2c_master_bus_handle_t i2c_ = nullptr;
  i2c_master_dev_handle_t rtc_dev_ = nullptr;
  i2c_master_dev_handle_t sht_dev_ = nullptr;
  SensorPCF85063 rtc_;
  bool rtc_ok_ = false;
  bool sht_ok_ = false;
  const char* rtc_error_ = "not started";
  adc_oneshot_unit_handle_t adc_ = nullptr;
  adc_cali_handle_t cali_ = nullptr;
  bool cali_ok_ = false;
  bool battery_has_estimate_ = false;
  float battery_smoothed_ = 0.0f;
};
