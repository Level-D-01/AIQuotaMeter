#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include "app_state.h"
#include "balance_guard.h"

constexpr size_t kMaxAccountProfiles = 16;
constexpr size_t kProfileLabelMax = 24; // UTF-8 bytes including NUL
constexpr size_t kApiKeyMax = 200;

struct AccountInfo {
  uint16_t id = 0;
  uint8_t provider = kProviderNone;
  char label[kProfileLabelMax]{};
};

struct AccountRuntime {
  bool valid = false;
  ProviderState state = ProviderState::Idle;
  bool usable = true;
};

// Materialized active-slot view for the network worker. Only the two bound API
// keys are copied here; the complete profile table stays in NVS / ConfigStore.
struct AppConfig {
  char wifiSsid[33]{};
  char wifiPass[65]{};
  uint16_t slotProfileId[2]{0, 0};
  uint8_t slotProvider[2]{kProviderNone, kProviderNone};
  char slotLabel[2][kProfileLabelMax]{};
  char slotKey[2][kApiKeyMax]{};
  uint32_t pollSeconds = 900;
  uint32_t frameIntervalSeconds = 60; // 0 = manual-only slideshow
  uint8_t photoUiMode = 0; // 0 = original full-screen raw album, 1 = info-bar LVGL album
  int16_t tzOffsetMinutes = 480; // fixed UTC offset; default Asia/Shanghai (UTC+8)
  bool animationsEnabled = true;
  uint8_t language = 0; // 0=简体中文, 1=English

  bool wifiReady() const { return wifiSsid[0] != '\0'; }
  bool slotReady(int slot) const { return slot >= 0 && slot < 2 && slotProfileId[slot] != 0 && slotKey[slot][0] != '\0'; }
};

// Durable settings and API-account profiles in the internal NVS namespace "aiqm".
// Secrets never enter logs. v0.7.0 migrates the legacy ds_key/xx_key pair into
// two default profiles and binds them to slot 0 / slot 1.
class ConfigStore {
 public:
  bool begin();
  AppConfig load();
  bool saveWifi(const char* ssid, const char* pass);
  bool clearWifi();
  bool savePollSeconds(uint32_t seconds);
  bool saveFrameInterval(uint32_t seconds);
  bool savePhotoUiMode(uint8_t mode);
  uint8_t loadPhotoUiMode();
  // Persists general display/network preferences (animations, language, timezone, poll).
  // Credentials and photoUiMode have their own setters; clearing credentials keeps all of them.
  bool savePreferences(bool animations, uint8_t language, int16_t tzOffsetMinutes, uint32_t pollSeconds);
  // Wipes Wi-Fi, every API account/profile, slot bindings and balances; display prefs remain.
  bool clearCredentials();

  // API account profiles. Keys are write-only through this API.
  size_t listAccounts(AccountInfo* out, size_t cap);
  bool getAccount(uint16_t id, AccountInfo& out);
  bool addAccount(uint8_t provider, const char* label, const char* key, uint16_t& idOut);
  bool updateAccount(uint16_t id, const char* label, const char* newKey, bool changeKey);
  bool deleteAccount(uint16_t id);
  bool bindAccount(uint8_t slot, uint16_t id); // id 0 unbinds
  bool getAccountKey(uint16_t id, char* out, size_t cap);
  bool hasProvider(uint8_t provider);
  // Legacy simple-console compatibility: update first account of provider or create
  // a default profile; bind it if it was not bound to a card yet.
  bool legacySetKey(uint8_t provider, const char* key);
  bool clearProviderAccounts(uint8_t provider);

  // Last-known-good snapshots are per-profile single NVS blobs.
  bool saveBalance(uint16_t profileId, const BalanceModel& value);
  bool loadBalance(uint16_t profileId, BalanceModel& value);

  // Balance Guard settings and per-profile rules/incident latches (namespace aiqm).
  // These records contain no API keys, Wi-Fi credentials or request bodies.
  bool loadGuardSettings(guardlogic::Settings& out);
  bool saveGuardSettings(const guardlogic::Settings& value);
  bool loadGuardProfile(uint16_t id, guardlogic::Profile& out);
  bool saveGuardProfile(const guardlogic::Profile& value);
  bool removeGuardProfile(uint16_t id);

  // Display-facing runtime status for the manager protocol; RAM only, not secrets.
  void setAccountRuntime(uint16_t id, ProviderState state, bool usable);
  void clearAccountRuntime(uint16_t id);
  bool getAccountRuntime(uint16_t id, AccountRuntime& out) const;

 private:
  bool migrateLegacy();
  Preferences prefs_;
  bool ready_ = false;
};
