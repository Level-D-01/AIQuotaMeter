#include "board.h"
#include "config.h"

#include <cmath>
#include <cstring>
#include <esp_log.h>
#include <esp_rom_sys.h>

namespace {
constexpr const char* TAG = "board";
Board* g_rtc_owner = nullptr;

bool rtcCallback(uint8_t address, uint8_t reg, uint8_t* buf, size_t len, bool writeReg, bool isWrite) {
  return g_rtc_owner && g_rtc_owner->rtcIo(address, reg, buf, len, writeReg, isWrite);
}

uint8_t crc8Shtc3(const uint8_t* data, size_t len) {
  uint8_t crc = 0xff;
  for(size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for(int bit = 0; bit < 8; ++bit) crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x31) : static_cast<uint8_t>(crc << 1);
  }
  return crc;
}

bool plausibleRtc(const RtcTime& t) {
  return t.year >= cfg::kMinPlausibleYear && t.year <= 2099 && t.month >= 1 && t.month <= 12 && t.day >= 1 && t.day <= 31 &&
         t.hour < 24 && t.minute < 60 && t.second < 60;
}

// A deliberately approximate 18650 open-circuit-voltage curve. It is not a fuel gauge.
constexpr uint16_t kBatteryCurve[][2] = {
    {4200, 100}, {4150, 95}, {4100, 90}, {4050, 85}, {4000, 80}, {3900, 65}, {3850, 55},
    {3800, 45}, {3750, 35}, {3700, 25}, {3650, 18}, {3600, 12}, {3500, 7}, {3400, 4}, {3300, 1}, {3000, 0},
};

int socFromMillivolts(float batteryVolts) {
  const float mv = batteryVolts * 1000.0f;
  if(mv >= kBatteryCurve[0][0]) return 100;
  for(size_t i = 1; i < sizeof(kBatteryCurve) / sizeof(kBatteryCurve[0]); ++i) {
    if(mv >= kBatteryCurve[i][0]) {
      const float hiV = kBatteryCurve[i - 1][0], loV = kBatteryCurve[i][0];
      const float hiP = kBatteryCurve[i - 1][1], loP = kBatteryCurve[i][1];
      return static_cast<int>(lroundf(loP + (hiP - loP) * (mv - loV) / (hiV - loV)));
    }
  }
  return 0;
}
} // namespace

bool Board::begin() {
  i2c_master_bus_config_t bus{};
  bus.clk_source = I2C_CLK_SRC_DEFAULT;
  bus.i2c_port = I2C_NUM_0;
  bus.sda_io_num = static_cast<gpio_num_t>(cfg::kI2cSda);
  bus.scl_io_num = static_cast<gpio_num_t>(cfg::kI2cScl);
  bus.glitch_ignore_cnt = 7;
  bus.flags.enable_internal_pullup = true;
  esp_err_t err = i2c_new_master_bus(&bus, &i2c_);
  if(err != ESP_OK) { ESP_LOGE(TAG, "i2c bus: %s", esp_err_to_name(err)); return false; }

  i2c_device_config_t dev{};
  dev.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  dev.scl_speed_hz = 300000;
  dev.device_address = cfg::kRtcAddress;
  err = i2c_master_bus_add_device(i2c_, &dev, &rtc_dev_);
  if(err != ESP_OK) { ESP_LOGE(TAG, "rtc i2c device: %s", esp_err_to_name(err)); return false; }
  dev.scl_speed_hz = 400000;
  dev.device_address = cfg::kShtc3Address;
  err = i2c_master_bus_add_device(i2c_, &dev, &sht_dev_);
  if(err != ESP_OK) { ESP_LOGE(TAG, "shtc3 i2c device: %s", esp_err_to_name(err)); return false; }

  g_rtc_owner = this;
  rtc_ok_ = rtc_.begin(rtcCallback);
  rtc_error_ = rtc_ok_ ? "ok" : "begin failed";
  ESP_LOGI(TAG, "RTC begin=%d", static_cast<int>(rtc_ok_));
  sht_ok_ = true;

  adc_oneshot_unit_init_cfg_t unit{};
  unit.unit_id = ADC_UNIT_1;
  if(adc_oneshot_new_unit(&unit, &adc_) != ESP_OK) { adc_ = nullptr; ESP_LOGW(TAG, "battery ADC unavailable"); return true; }
  adc_oneshot_chan_cfg_t chan{};
  chan.atten = ADC_ATTEN_DB_12;
  chan.bitwidth = ADC_BITWIDTH_12;
  if(adc_oneshot_config_channel(adc_, ADC_CHANNEL_3, &chan) != ESP_OK) { ESP_LOGW(TAG, "battery ADC channel failed"); }
  adc_cali_curve_fitting_config_t cali{};
  cali.unit_id = ADC_UNIT_1;
  cali.chan = ADC_CHANNEL_3;
  cali.atten = ADC_ATTEN_DB_12;
  cali.bitwidth = ADC_BITWIDTH_12;
  cali_ok_ = adc_cali_create_scheme_curve_fitting(&cali, &cali_) == ESP_OK;
  ESP_LOGI(TAG, "battery ADC ready=%d cali=%d", static_cast<int>(adc_ != nullptr), static_cast<int>(cali_ok_));
  return true;
}

bool Board::rtcIo(uint8_t, uint8_t reg, uint8_t* buf, size_t len, bool writeReg, bool isWrite) {
  if(!rtc_dev_) return false;
  esp_err_t err;
  if(isWrite) {
    if(writeReg) {
      uint8_t tmp[16];
      if(len > sizeof(tmp) - 1) return false;
      tmp[0] = reg;
      memcpy(tmp + 1, buf, len);
      err = i2c_master_transmit(rtc_dev_, tmp, len + 1, pdMS_TO_TICKS(100));
    } else {
      err = i2c_master_transmit(rtc_dev_, buf, len, pdMS_TO_TICKS(100));
    }
  } else {
    if(writeReg) err = i2c_master_transmit_receive(rtc_dev_, &reg, 1, buf, len, pdMS_TO_TICKS(100));
    else err = i2c_master_receive(rtc_dev_, buf, len, pdMS_TO_TICKS(100));
  }
  return err == ESP_OK;
}

bool Board::readRtcUtc(RtcTime& out) {
  if(!rtc_ok_) { rtc_error_ = "begin failed"; return false; }
  if(!rtc_.isClockIntegrityGuaranteed()) {
    rtc_error_ = "oscillator stopped since reset";
    return false;
  }
  const RTC_DateTime dt = rtc_.getDateTime();
  RtcTime t{};
  t.year = dt.getYear(); t.month = dt.getMonth(); t.day = dt.getDay();
  t.hour = dt.getHour(); t.minute = dt.getMinute(); t.second = dt.getSecond();
  t.weekday = dt.getWeek();
  if(!plausibleRtc(t)) { rtc_error_ = "implausible date"; return false; }
  rtc_error_ = "ok";
  out = t;
  return true;
}

bool Board::writeRtcUtc(time_t epoch) {
  if(!rtc_ok_) return false;
  struct tm utc{};
  gmtime_r(&epoch, &utc);
  RTC_DateTime dt(static_cast<uint16_t>(utc.tm_year + 1900), static_cast<uint8_t>(utc.tm_mon + 1), static_cast<uint8_t>(utc.tm_mday),
                 static_cast<uint8_t>(utc.tm_hour), static_cast<uint8_t>(utc.tm_min), static_cast<uint8_t>(utc.tm_sec), static_cast<uint8_t>(utc.tm_wday));
  rtc_.setDateTime(dt);
  RtcTime check{};
  return readRtcUtc(check);
}

bool Board::readEnvironment(float& tempC, float& humidityRh) {
  if(!sht_dev_) return false;
  static const uint8_t kWake[] = {0x35, 0x17};
  static const uint8_t kMeasure[] = {0x78, 0x66};
  static const uint8_t kSleep[] = {0xb0, 0x98};
  uint8_t raw[6]{};
  if(i2c_master_transmit(sht_dev_, kWake, 2, 100) != ESP_OK) return false;
  esp_rom_delay_us(350);
  bool ok = i2c_master_transmit(sht_dev_, kMeasure, 2, 100) == ESP_OK;
  if(ok) vTaskDelay(pdMS_TO_TICKS(20));
  if(ok) ok = i2c_master_receive(sht_dev_, raw, sizeof(raw), 100) == ESP_OK;
  i2c_master_transmit(sht_dev_, kSleep, 2, 100);
  if(!ok || crc8Shtc3(raw, 2) != raw[2] || crc8Shtc3(raw + 3, 2) != raw[5]) return false;
  const uint16_t tr = (static_cast<uint16_t>(raw[0]) << 8) | raw[1];
  const uint16_t hr = (static_cast<uint16_t>(raw[3]) << 8) | raw[4];
  tempC = -45.0f + 175.0f * static_cast<float>(tr) / 65536.0f;
  humidityRh = 100.0f * static_cast<float>(hr) / 65536.0f;
  return true;
}

bool Board::readBattery(float& voltage, int& percent) {
  voltage = 0.0f; percent = -1;
  if(!adc_) return false;
  float sum = 0.0f;
  int valid = 0;
  for(int i = 0; i < 16; ++i) {
    int raw = 0, mv = 0;
    if(adc_oneshot_read(adc_, ADC_CHANNEL_3, &raw) != ESP_OK) continue;
    if(cali_ok_ && adc_cali_raw_to_voltage(cali_, raw, &mv) == ESP_OK) sum += static_cast<float>(mv);
    else sum += static_cast<float>(raw) * 3100.0f / 4095.0f;
    ++valid;
  }
  if(valid == 0) return false;
  voltage = (sum / valid) * cfg::kBatteryDivider / 1000.0f;
  if(voltage < 2.5f || voltage > 4.55f) return false;
  const float rawSoc = static_cast<float>(socFromMillivolts(voltage));
  // Slow filter for the first engineering firmware; it intentionally never pretends to know charge direction.
  if(!battery_has_estimate_) { battery_smoothed_ = rawSoc; battery_has_estimate_ = true; }
  else battery_smoothed_ = battery_smoothed_ * 0.8f + rawSoc * 0.2f;
  percent = static_cast<int>(lroundf(battery_smoothed_));
  return true;
}
