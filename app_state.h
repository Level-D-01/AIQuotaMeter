#pragma once

#include <stdint.h>

constexpr uint8_t kProviderDeepSeek = 0;
constexpr uint8_t kProviderXixiapi = 1;
constexpr uint8_t kProviderNone = 2;

// Small, display-facing snapshot of application state.
// Networking will update its balance fields only after a complete valid response.
enum class ProviderState : uint8_t {
  NotConfigured,
  Idle,
  Fetching,
  Fresh,
  Stale,
  AuthError,
  ProtocolError,
  NetworkError,
};

struct BalanceModel {
  ProviderState state = ProviderState::NotConfigured;
  bool usable = true;
  char amount[20] = "--";
  char currency[8] = "";
  char updated[16] = "";
  uint32_t fetchedAt = 0;
  bool numeric = false; // amount parsed as non-negative micros (UNLIMITED/-- are non-numeric)
  int64_t amountMicros = 0;
};

enum class OtaStage : uint8_t { Idle, Preparing, Downloading, Verifying, Rebooting, Failed };

// 30 s environment samples, newest last. 1,440 points = 12 hours.
constexpr int kEnvHistoryMax = 1440;
struct EnvSample {
  uint32_t epoch = 0;
  int16_t tempDeci = 0; // tenths of degC
  uint16_t rhDeci = 0;  // tenths of %RH
};
struct EnvHistoryModel {
  EnvSample samples[kEnvHistoryMax]{};
  uint16_t count = 0;
  void clear() { count = 0; }
  const EnvSample& at(int i) const { return samples[i]; }
  void push(const EnvSample& s) {
    if(count < kEnvHistoryMax) { samples[count++] = s; return; }
    for(int i = 1; i < kEnvHistoryMax; ++i) samples[i - 1] = samples[i];
    samples[kEnvHistoryMax - 1] = s;
  }
};

struct SlotInfo {
  uint8_t provider = 2; // 0 DeepSeek, 1 xixiapi, 2 unbound
  uint16_t profileId = 0;
  char alias[24] = "";
};

struct SlotGuardModel {
  uint8_t activeMask = 0;
  bool trendValid = false;
  bool trendInfinite = false;
  uint8_t trendReason = 0;
  int64_t dailyBurnMicros = 0;
  uint32_t daysLeftMilli = 0;
  uint32_t coveredSeconds = 0;
  char trendCurrency[8] = "";
};

struct AppModel {
  bool timeValid = false;
  int hour = 0, minute = 0, second = 0;
  int year = 0, month = 0, day = 0, weekday = 0;
  bool envValid = false;
  float tempC = 0.0f;
  float humidity = 0.0f;
  bool batteryValid = false;
  int batteryPercent = -1;
  float batteryVolts = 0.0f;
  bool wifiConfigured = false;
  bool wifiConnected = false;
  int16_t wifiRssiLast = 0; // last connected RSSI in dBm (negative; 0 = unavailable)
  bool animationsEnabled = true;
  uint8_t language = 0; // 0=简体中文, 1=English
  int16_t tzOffsetMinutes = 480; // fixed UTC offset, default UTC+8
  uint32_t pollSeconds = 900;
  uint8_t photoUiMode = 0; // 0=full-screen raw photo, 1=info-bar photo page
  OtaStage otaStage = OtaStage::Idle;
  uint8_t otaPercent = 0;
  EnvHistoryModel* envHistory = nullptr; // allocated in PSRAM at boot to preserve internal heap for TLS/OTA
  SlotInfo slots[2];
  BalanceModel deepseek; // legacy names = slot 0 / slot 1 cards respectively
  BalanceModel xixiapi;
  SlotGuardModel guardSlot[2];
};

enum class KeyEvent : uint8_t { None, KeyShort, KeyLong, BootShort, BootLong };
