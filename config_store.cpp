#include "config_store.h"
#include "ui_label_chars.h"
#include "money_utils.h"
#include <esp_log.h>
#include <cstring>

namespace {
constexpr const char* TAG = "cfg";
constexpr const char* kNamespace = "aiqm";
constexpr uint8_t kAccountsVersion = 1;
constexpr uint32_t kCacheMagic = 0x41514d31; // AQM1
constexpr uint32_t kProfileMagic = 0x41514d50; // AQMP
struct BalanceCacheRecord {
  uint32_t magic = kCacheMagic;
  uint32_t fetchedAt = 0;
  uint8_t usable = 1;
  uint8_t reserved[3]{};
  char amount[20]{};
  char currency[8]{};
  char updated[16]{};
};
struct ProfileMetaRecord {
  uint32_t magic = kProfileMagic;
  uint16_t id = 0;
  uint8_t provider = kProviderNone;
  uint8_t reserved = 0;
  char label[kProfileLabelMax]{};
};
constexpr uint32_t kGuardSettingsMagic = 0x41514753; // AQGS
constexpr uint32_t kGuardProfileMagic = 0x41514750;  // AQGP
constexpr uint8_t kGuardRecordVersion = 1;
struct GuardSettingsRecord {
  uint32_t magic = kGuardSettingsMagic;
  uint8_t version = kGuardRecordVersion;
  uint8_t autoSound = 0, volume = 50, quietEnabled = 1;
  uint16_t quietStartMin = 22 * 60, quietEndMin = 8 * 60, repeatMinutes = 60;
};
struct GuardProfileRecord {
  uint32_t magic = kGuardProfileMagic;
  uint8_t version = kGuardRecordVersion;
  uint8_t enabled = 0, lowEnabled = 0, runwayDays = 0;
  int64_t lowMicros = 0;
  char currency[8]{};
  uint8_t activeMask = 0, ackedMask = 0, soundedMask = 0, reserved0 = 0;
  uint32_t lastSoundEpoch[guardlogic::ReasonCount]{};
  uint32_t lastAlertEpoch = 0;
  uint32_t freshEpoch = 0;
  uint8_t hasFresh = 0;
  uint8_t reserved[3]{};
};
void guardKeyName(char out[8], uint16_t id) { snprintf(out, 8, "gp%02u", static_cast<unsigned>(id)); }
void loadGuardSettingsLocked(Preferences& p, GuardSettingsRecord& rec) {
  if(p.getBytesLength("guardset") != sizeof(rec) || p.getBytes("guardset", &rec, sizeof(rec)) != sizeof(rec)) rec = GuardSettingsRecord{};
}
void resetGuardProfileRuntime(Preferences& p, uint16_t id) {
  if(id < 1 || id > kMaxAccountProfiles) return;
  char name[8]; guardKeyName(name, id);
  GuardProfileRecord rec;
  if(p.getBytesLength(name) != sizeof(rec) || p.getBytes(name, &rec, sizeof(rec)) != sizeof(rec) || rec.magic != kGuardProfileMagic) return;
  rec.activeMask = rec.ackedMask = rec.soundedMask = 0;
  memset(rec.lastSoundEpoch, 0, sizeof(rec.lastSoundEpoch));
  rec.lastAlertEpoch = 0; rec.freshEpoch = 0; rec.hasFresh = 0;
  p.putBytes(name, &rec, sizeof(rec));
}
AccountRuntime g_runtime[kMaxAccountProfiles + 1];

void copyFromPreferences(Preferences& p, const char* key, char* dst, size_t cap) {
  if(!dst || cap == 0) return;
  dst[0] = '\0';
  String s = p.getString(key, "");
  if(s.length() >= cap) s = s.substring(0, cap - 1);
  memcpy(dst, s.c_str(), s.length() + 1);
}

const char* slotKeyName(uint8_t slot) { return slot == 0 ? "s0" : "s1"; }
void profileKeyName(char out[8], const char* prefix, uint16_t id) { snprintf(out, 8, "%s%02u", prefix, static_cast<unsigned>(id)); }

bool validId(uint16_t id) { return id >= 1 && id <= kMaxAccountProfiles; }
bool validProvider(uint8_t p) { return p == kProviderDeepSeek || p == kProviderXixiapi; }
const char* defaultLabel(uint8_t provider) { return provider == kProviderDeepSeek ? "DeepSeek 1" : "xixiapi 1"; }

bool normalizeLabel(uint8_t provider, const char* src, char out[kProfileLabelMax]) {
  if(!out) return false;
  out[0] = '\0';
  const char* p = src ? src : "";
  while(*p == ' ' || *p == '\t') ++p;
  size_t len = strlen(p);
  while(len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) --len;
  if(len == 0) { snprintf(out, kProfileLabelMax, "%s", defaultLabel(provider)); return true; }
  if(len >= kProfileLabelMax) return false;
  for(size_t i = 0; i < len; ++i) { const unsigned char c = static_cast<unsigned char>(p[i]); if(c < 0x20 || c == 0x7f) return false; }
  // Non-ASCII aliases must use glyphs embedded in all three UI fonts (no tofu boxes).
  size_t i = 0;
  while(i < len) {
    const unsigned char c = static_cast<unsigned char>(p[i]);
    if(c < 0x80) { ++i; continue; }
    size_t seq = (c >= 0xF0 && c <= 0xF4) ? 4 : ((c >= 0xE0 && c <= 0xEF) ? 3 : ((c >= 0xC2 && c <= 0xDF) ? 2 : 0));
    if(seq == 0 || i + seq > len) return false;
    char u[5]{}; memcpy(u, p + i, seq); u[seq] = '\0';
    for(size_t k = 1; k < seq; ++k) if((static_cast<unsigned char>(u[k]) & 0xC0) != 0x80) return false;
    if(!strstr(kUiLabelChars, u)) return false;
    i += seq;
  }
  memcpy(out, p, len); out[len] = '\0';
  return true;
}

bool validKeyString(const char* key) {
  if(!key) return false;
  const size_t n = strlen(key);
  if(n == 0 || n >= kApiKeyMax) return false;
  for(size_t i = 0; i < n; ++i) { const unsigned char c = static_cast<unsigned char>(key[i]); if(c < 0x21 || c > 0x7e) return false; }
  return true;
}

bool readMeta(Preferences& p, uint16_t id, ProfileMetaRecord& m) {
  m = ProfileMetaRecord{};
  if(!validId(id)) return false;
  char name[8]; profileKeyName(name, "pm", id);
  if(p.getBytesLength(name) != sizeof(m)) return false;
  if(p.getBytes(name, &m, sizeof(m)) != sizeof(m)) return false;
  if(m.magic != kProfileMagic || m.id != id || !validProvider(m.provider)) return false;
  m.label[kProfileLabelMax - 1] = '\0';
  return true;
}
bool writeMeta(Preferences& p, const ProfileMetaRecord& m) {
  char name[8]; profileKeyName(name, "pm", m.id);
  return p.putBytes(name, &m, sizeof(m)) == sizeof(m);
}
bool readProfileKey(Preferences& p, uint16_t id, char* out, size_t cap) {
  if(!out || cap == 0 || !validId(id)) return false;
  out[0] = '\0';
  char name[8]; profileKeyName(name, "pk", id);
  String s = p.getString(name, "");
  if(s.length() == 0 || s.length() >= cap) return false;
  memcpy(out, s.c_str(), s.length() + 1);
  return true;
}
void cacheKeyName(char out[8], uint16_t id) { profileKeyName(out, "pc", id); }
bool readCache(Preferences& p, uint16_t id, BalanceCacheRecord& rec) {
  if(!validId(id)) return false;
  char name[8]; cacheKeyName(name, id);
  if(p.getBytesLength(name) != sizeof(rec)) return false;
  if(p.getBytes(name, &rec, sizeof(rec)) != sizeof(rec)) return false;
  if(rec.magic != kCacheMagic || rec.fetchedAt == 0 || rec.amount[0] == '\0') return false;
  rec.amount[sizeof(rec.amount) - 1] = '\0'; rec.currency[sizeof(rec.currency) - 1] = '\0'; rec.updated[sizeof(rec.updated) - 1] = '\0';
  return true;
}

} // namespace

bool ConfigStore::begin() {
  ready_ = prefs_.begin(kNamespace, false);
  if(!ready_) ESP_LOGW(TAG, "NVS open failed");
  if(ready_) migrateLegacy();
  for(size_t i = 0; i < kMaxAccountProfiles + 1; ++i) g_runtime[i] = AccountRuntime{};
  return ready_;
}

bool ConfigStore::migrateLegacy() {
  if(!ready_) return false;
  if(prefs_.getUChar("acct_ver", 0) >= kAccountsVersion) return true;
  bool anyProfile = false;
  for(uint16_t id = 1; id <= kMaxAccountProfiles; ++id) { ProfileMetaRecord m; if(readMeta(prefs_, id, m)) { anyProfile = true; break; } }
  if(!anyProfile) {
    char ds[kApiKeyMax]{}; char xx[kApiKeyMax]{};
    copyFromPreferences(prefs_, "ds_key", ds, sizeof(ds));
    copyFromPreferences(prefs_, "xx_key", xx, sizeof(xx));
    uint16_t dsId = 0, xxId = 0;
    bool ok = true;
    if(ds[0]) { if(!addAccount(kProviderDeepSeek, "DeepSeek 1", ds, dsId)) ok = false; else prefs_.putUInt("s0", dsId); }
    if(xx[0]) { if(!addAccount(kProviderXixiapi, "xixiapi 1", xx, xxId)) ok = false; else prefs_.putUInt("s1", xxId); }
    BalanceCacheRecord rec;
    if(dsId) { if(prefs_.getBytesLength("ds_cache") == sizeof(rec) && prefs_.getBytes("ds_cache", &rec, sizeof(rec)) == sizeof(rec)) { char n[8]; cacheKeyName(n, dsId); prefs_.putBytes(n, &rec, sizeof(rec)); } }
    if(xxId) { if(prefs_.getBytesLength("xx_cache") == sizeof(rec) && prefs_.getBytes("xx_cache", &rec, sizeof(rec)) == sizeof(rec)) { char n[8]; cacheKeyName(n, xxId); prefs_.putBytes(n, &rec, sizeof(rec)); } }
    memset(ds, 0, sizeof(ds)); memset(xx, 0, sizeof(xx));
    if(!ok) return false;
  }
  prefs_.remove("ds_key"); prefs_.remove("xx_key"); prefs_.remove("ds_cache"); prefs_.remove("xx_cache");
  prefs_.putUChar("acct_ver", kAccountsVersion);
  return true;
}

AppConfig ConfigStore::load() {
  AppConfig cfg;
  if(!ready_) return cfg;
  copyFromPreferences(prefs_, "wifi_s", cfg.wifiSsid, sizeof(cfg.wifiSsid));
  copyFromPreferences(prefs_, "wifi_p", cfg.wifiPass, sizeof(cfg.wifiPass));
  const uint32_t poll = prefs_.getUInt("poll_s", cfg.pollSeconds);
  if(poll >= 60 && poll <= 86400) cfg.pollSeconds = poll;
  const uint32_t frame = prefs_.getUInt("frame_s", cfg.frameIntervalSeconds);
  if(frame == 0 || (frame >= 10 && frame <= 86400)) cfg.frameIntervalSeconds = frame;
  cfg.photoUiMode = loadPhotoUiMode();
  const int32_t tz = prefs_.getInt("tz_min", cfg.tzOffsetMinutes);
  if(tz >= -720 && tz <= 840 && tz % 30 == 0) cfg.tzOffsetMinutes = static_cast<int16_t>(tz);
  const uint8_t lang = prefs_.getUChar("lang", cfg.language);
  if(lang <= 1) cfg.language = lang;
  cfg.animationsEnabled = prefs_.getBool("anim", cfg.animationsEnabled);
  for(uint8_t slot = 0; slot < 2; ++slot) {
    cfg.slotProfileId[slot] = 0; cfg.slotProvider[slot] = kProviderNone; cfg.slotLabel[slot][0] = '\0'; cfg.slotKey[slot][0] = '\0';
    const uint16_t id = static_cast<uint16_t>(prefs_.getUInt(slotKeyName(slot), 0));
    ProfileMetaRecord m;
    if(!readMeta(prefs_, id, m)) continue;
    cfg.slotProfileId[slot] = id; cfg.slotProvider[slot] = m.provider;
    strncpy(cfg.slotLabel[slot], m.label, kProfileLabelMax - 1); cfg.slotLabel[slot][kProfileLabelMax - 1] = '\0';
    if(!readProfileKey(prefs_, id, cfg.slotKey[slot], kApiKeyMax)) { cfg.slotProfileId[slot] = 0; cfg.slotProvider[slot] = kProviderNone; cfg.slotLabel[slot][0] = '\0'; }
  }
  return cfg;
}

bool ConfigStore::saveWifi(const char* ssid, const char* pass) {
  if(!ready_ || !ssid || !pass) return false;
  const size_t sl = strlen(ssid), pl = strlen(pass);
  if(sl == 0 || sl >= sizeof(((AppConfig*)nullptr)->wifiSsid) || pl >= sizeof(((AppConfig*)nullptr)->wifiPass)) return false;
  if(prefs_.putString("wifi_s", ssid) != sl) return false;
  // Empty passphrase means an open network. Remove any old password so it cannot leak into the new config.
  if(pl == 0) { prefs_.remove("wifi_p"); return true; }
  if(prefs_.putString("wifi_p", pass) != pl) return false;
  return true;
}

bool ConfigStore::clearWifi() {
  if(!ready_) return false;
  const bool a = prefs_.remove("wifi_s");
  const bool b = prefs_.remove("wifi_p");
  return a && b;
}

bool ConfigStore::savePollSeconds(uint32_t seconds) {
  if(!ready_ || seconds < 60 || seconds > 86400) return false;
  return prefs_.putUInt("poll_s", seconds) > 0;
}

bool ConfigStore::saveFrameInterval(uint32_t seconds) {
  if(!ready_ || !(seconds == 0 || (seconds >= 10 && seconds <= 86400))) return false;
  return prefs_.putUInt("frame_s", seconds) > 0;
}

uint8_t ConfigStore::loadPhotoUiMode() {
  if(!ready_) return 0;
  const uint8_t mode = prefs_.getUChar("photo_ui", 0);
  return mode <= 1 ? mode : 0; // missing/corrupt NVS falls back to the original full-screen UI
}

bool ConfigStore::savePhotoUiMode(uint8_t mode) {
  if(!ready_ || mode > 1) return false;
  return prefs_.putUChar("photo_ui", mode) == 1;
}

bool ConfigStore::savePreferences(bool animations, uint8_t language, int16_t tzOffsetMinutes, uint32_t pollSeconds) {
  if(!ready_ || language > 1 || tzOffsetMinutes < -720 || tzOffsetMinutes > 840 || tzOffsetMinutes % 30 != 0 || pollSeconds < 60 || pollSeconds > 86400) return false;
  const bool a = prefs_.putBool("anim", animations) == 1;
  const bool b = prefs_.putUChar("lang", language) == 1;
  const bool c = prefs_.putInt("tz_min", static_cast<int32_t>(tzOffsetMinutes)) == 4;
  const bool d = prefs_.putUInt("poll_s", pollSeconds) == 4;
  return a && b && c && d;
}

size_t ConfigStore::listAccounts(AccountInfo* out, size_t cap) {
  if(!ready_) return 0;
  size_t n = 0;
  for(uint16_t id = 1; id <= kMaxAccountProfiles; ++id) {
    ProfileMetaRecord m; if(!readMeta(prefs_, id, m)) continue;
    if(out && n < cap) { out[n].id = id; out[n].provider = m.provider; memcpy(out[n].label, m.label, kProfileLabelMax); }
    ++n;
  }
  return n < cap ? n : cap;
}

bool ConfigStore::getAccount(uint16_t id, AccountInfo& out) {
  ProfileMetaRecord m; if(!ready_ || !readMeta(prefs_, id, m)) return false;
  out.id = id; out.provider = m.provider; memcpy(out.label, m.label, kProfileLabelMax); return true;
}

bool ConfigStore::addAccount(uint8_t provider, const char* label, const char* key, uint16_t& idOut) {
  idOut = 0;
  if(!ready_ || !validProvider(provider) || !validKeyString(key)) return false;
  char norm[kProfileLabelMax]; if(!normalizeLabel(provider, label, norm)) return false;
  uint16_t id = 0;
  for(uint16_t candidate = 1; candidate <= kMaxAccountProfiles; ++candidate) { ProfileMetaRecord m; if(!readMeta(prefs_, candidate, m)) { id = candidate; break; } }
  if(id == 0) return false;
  char kn[8]; profileKeyName(kn, "pk", id);
  const size_t n = strlen(key);
  if(prefs_.putString(kn, key) != n) return false;
  ProfileMetaRecord m; m.id = id; m.provider = provider; memcpy(m.label, norm, kProfileLabelMax);
  if(!writeMeta(prefs_, m)) { prefs_.remove(kn); return false; }
  clearAccountRuntime(id); idOut = id; return true;
}

bool ConfigStore::updateAccount(uint16_t id, const char* label, const char* newKey, bool changeKey) {
  ProfileMetaRecord m; if(!ready_ || !readMeta(prefs_, id, m)) return false;
  char norm[kProfileLabelMax]; const char* newLabel = nullptr;
  if(label) { if(!normalizeLabel(m.provider, label, norm)) return false; newLabel = norm; }
  if(changeKey && !validKeyString(newKey)) return false; // validate everything before any NVS write
  if(newLabel) { memcpy(m.label, norm, kProfileLabelMax); if(!writeMeta(prefs_, m)) return false; }
  if(changeKey) {
    char kn[8]; profileKeyName(kn, "pk", id); if(prefs_.putString(kn, newKey) != strlen(newKey)) return false;
    char cn[8]; cacheKeyName(cn, id); prefs_.remove(cn); clearAccountRuntime(id);
    resetGuardProfileRuntime(prefs_, id);
  }
  return true;
}

bool ConfigStore::deleteAccount(uint16_t id) {
  if(!ready_ || !validId(id)) return false;
  ProfileMetaRecord m; if(!readMeta(prefs_, id, m)) return false;
  char kn[8], cn[8], mn[8]; profileKeyName(kn, "pk", id); profileKeyName(mn, "pm", id); cacheKeyName(cn, id);
  prefs_.remove(kn); prefs_.remove(cn); prefs_.remove(mn);
  char gn[8]; guardKeyName(gn, id); prefs_.remove(gn);
  for(uint8_t slot = 0; slot < 2; ++slot) if(prefs_.getUInt(slotKeyName(slot), 0) == id) prefs_.remove(slotKeyName(slot));
  clearAccountRuntime(id); return true;
}

bool ConfigStore::bindAccount(uint8_t slot, uint16_t id) {
  if(!ready_ || slot > 1) return false;
  const uint16_t old = static_cast<uint16_t>(prefs_.getUInt(slotKeyName(slot), 0));
  if(id == 0) { prefs_.remove(slotKeyName(slot)); if(old) clearAccountRuntime(old); return true; }
  if(id > kMaxAccountProfiles) return false;
  AccountInfo info; if(!getAccount(id, info)) return false;
  const bool ok = prefs_.putUInt(slotKeyName(slot), id) > 0;
  if(ok) { if(old && old != id) clearAccountRuntime(old); clearAccountRuntime(id); }
  return ok;
}

bool ConfigStore::getAccountKey(uint16_t id, char* out, size_t cap) { return ready_ && readProfileKey(prefs_, id, out, cap); }

bool ConfigStore::hasProvider(uint8_t provider) {
  if(!ready_ || !validProvider(provider)) return false;
  for(uint16_t id = 1; id <= kMaxAccountProfiles; ++id) { ProfileMetaRecord m; if(readMeta(prefs_, id, m) && m.provider == provider) return true; }
  return false;
}

bool ConfigStore::legacySetKey(uint8_t provider, const char* key) {
  if(!ready_ || !validProvider(provider) || !validKeyString(key)) return false;
  uint16_t id = 0;
  for(uint16_t i = 1; i <= kMaxAccountProfiles; ++i) { ProfileMetaRecord m; if(readMeta(prefs_, i, m) && m.provider == provider) { id = i; break; } }
  if(id == 0) { if(!addAccount(provider, nullptr, key, id)) return false; }
  else { char kn[8]; profileKeyName(kn, "pk", id); if(prefs_.putString(kn, key) != strlen(key)) return false; char cn[8]; cacheKeyName(cn, id); prefs_.remove(cn); clearAccountRuntime(id); resetGuardProfileRuntime(prefs_, id); }
  bool bound = false; for(uint8_t s = 0; s < 2; ++s) if(prefs_.getUInt(slotKeyName(s), 0) == id) bound = true;
  if(!bound) { for(uint8_t s = 0; s < 2; ++s) if(prefs_.getUInt(slotKeyName(s), 0) == 0) { prefs_.putUInt(slotKeyName(s), id); break; } }
  return true;
}

bool ConfigStore::clearProviderAccounts(uint8_t provider) {
  if(!ready_ || !validProvider(provider)) return false;
  bool any = false;
  for(uint16_t id = 1; id <= kMaxAccountProfiles; ++id) { ProfileMetaRecord m; if(readMeta(prefs_, id, m) && m.provider == provider) { deleteAccount(id); any = true; } }
  return any;
}

bool ConfigStore::clearCredentials() {
  if(!ready_) return false;
  prefs_.remove("wifi_s"); prefs_.remove("wifi_p");
  for(uint16_t id = 1; id <= kMaxAccountProfiles; ++id) { ProfileMetaRecord m; if(readMeta(prefs_, id, m)) deleteAccount(id); }
  prefs_.remove("s0"); prefs_.remove("s1");
  prefs_.remove("ds_key"); prefs_.remove("xx_key"); prefs_.remove("ds_cache"); prefs_.remove("xx_cache");
  for(uint16_t id = 1; id <= kMaxAccountProfiles; ++id) { char gn[8]; guardKeyName(gn, id); prefs_.remove(gn); }
  return true;
}

bool ConfigStore::saveBalance(uint16_t profileId, const BalanceModel& value) {
  if(!ready_ || !validId(profileId)) return false;
  BalanceCacheRecord rec;
  rec.fetchedAt = value.fetchedAt; rec.usable = value.usable ? 1 : 0;
  strncpy(rec.amount, value.amount, sizeof(rec.amount) - 1);
  strncpy(rec.currency, value.currency, sizeof(rec.currency) - 1);
  strncpy(rec.updated, value.updated, sizeof(rec.updated) - 1);
  char name[8]; cacheKeyName(name, profileId);
  return prefs_.putBytes(name, &rec, sizeof(rec)) == sizeof(rec);
}

bool ConfigStore::loadBalance(uint16_t profileId, BalanceModel& value) {
  if(!ready_) return false;
  BalanceCacheRecord rec;
  if(!readCache(prefs_, profileId, rec)) return false;
  value.amount[0] = '\0'; value.currency[0] = '\0'; value.updated[0] = '\0';
  strncpy(value.amount, rec.amount, sizeof(value.amount) - 1);
  strncpy(value.currency, rec.currency, sizeof(value.currency) - 1);
  strncpy(value.updated, rec.updated, sizeof(value.updated) - 1);
  value.usable = rec.usable != 0; value.fetchedAt = rec.fetchedAt; value.state = ProviderState::Stale;
  value.numeric = moneyutil::parse(value.amount, value.amountMicros) && value.amountMicros >= 0;
  if(!value.numeric) value.amountMicros = 0;
  return true;
}

void ConfigStore::setAccountRuntime(uint16_t id, ProviderState state, bool usable) {
  if(!validId(id)) return;
  g_runtime[id].valid = true; g_runtime[id].state = state; g_runtime[id].usable = usable;
}
void ConfigStore::clearAccountRuntime(uint16_t id) { if(validId(id)) g_runtime[id] = AccountRuntime{}; }
bool ConfigStore::getAccountRuntime(uint16_t id, AccountRuntime& out) const { if(!validId(id) || !g_runtime[id].valid) return false; out = g_runtime[id]; return true; }

bool ConfigStore::loadGuardSettings(guardlogic::Settings& out) {
  if(!ready_) return false;
  GuardSettingsRecord rec; loadGuardSettingsLocked(prefs_, rec);
  if(rec.magic != kGuardSettingsMagic || rec.version != kGuardRecordVersion) return false;
  guardlogic::Settings s; s.autoSound = rec.autoSound != 0; s.volume = rec.volume; s.quietEnabled = rec.quietEnabled != 0;
  s.quietStartMin = rec.quietStartMin; s.quietEndMin = rec.quietEndMin; s.repeatMinutes = rec.repeatMinutes;
  if(!guardlogic::validSettings(s)) return false; out = s; return true;
}

bool ConfigStore::saveGuardSettings(const guardlogic::Settings& value) {
  if(!ready_ || !guardlogic::validSettings(value)) return false;
  GuardSettingsRecord rec;
  rec.autoSound = value.autoSound ? 1 : 0; rec.volume = value.volume; rec.quietEnabled = value.quietEnabled ? 1 : 0;
  rec.quietStartMin = value.quietStartMin; rec.quietEndMin = value.quietEndMin; rec.repeatMinutes = value.repeatMinutes;
  return prefs_.putBytes("guardset", &rec, sizeof(rec)) == sizeof(rec);
}

bool ConfigStore::loadGuardProfile(uint16_t id, guardlogic::Profile& out) {
  if(!ready_ || !validId(id)) return false;
  char name[8]; guardKeyName(name, id); GuardProfileRecord rec;
  if(prefs_.getBytesLength(name) != sizeof(rec) || prefs_.getBytes(name, &rec, sizeof(rec)) != sizeof(rec)) return false;
  if(rec.magic != kGuardProfileMagic || rec.version != kGuardRecordVersion) return false;
  guardlogic::Rule rule; rule.enabled = rec.enabled != 0; rule.lowEnabled = rec.lowEnabled != 0; rule.lowMicros = rec.lowMicros; rule.runwayDays = rec.runwayDays;
  memcpy(rule.currency, rec.currency, sizeof(rule.currency)); rule.currency[sizeof(rule.currency) - 1] = '\0';
  if(!guardlogic::validRule(rule)) return false;
  out = guardlogic::Profile{}; out.id = id; out.rule = rule;
  const uint8_t validBits = static_cast<uint8_t>((1u << guardlogic::ReasonCount) - 1u);
  out.activeMask = rec.activeMask & validBits; out.ackedMask = static_cast<uint8_t>(rec.ackedMask & out.activeMask);
  out.soundedMask = static_cast<uint8_t>(rec.soundedMask & out.activeMask);
  memcpy(out.lastSoundEpoch, rec.lastSoundEpoch, sizeof(out.lastSoundEpoch));
  out.lastAlertEpoch = rec.lastAlertEpoch; out.freshEpoch = rec.freshEpoch; out.hasFresh = rec.hasFresh != 0;
  return true;
}

bool ConfigStore::saveGuardProfile(const guardlogic::Profile& value) {
  if(!ready_ || !validId(value.id) || !guardlogic::validRule(value.rule)) return false;
  GuardProfileRecord rec;
  rec.enabled = value.rule.enabled ? 1 : 0; rec.lowEnabled = value.rule.lowEnabled ? 1 : 0; rec.runwayDays = value.rule.runwayDays;
  rec.lowMicros = value.rule.lowMicros; memcpy(rec.currency, value.rule.currency, sizeof(rec.currency));
  const uint8_t active = value.rule.enabled ? static_cast<uint8_t>(value.activeMask & 0x1f) : 0;
  rec.activeMask = active; rec.ackedMask = static_cast<uint8_t>(value.ackedMask & active); rec.soundedMask = static_cast<uint8_t>(value.soundedMask & active);
  memcpy(rec.lastSoundEpoch, value.lastSoundEpoch, sizeof(rec.lastSoundEpoch));
  rec.lastAlertEpoch = value.lastAlertEpoch; rec.freshEpoch = value.freshEpoch; rec.hasFresh = value.hasFresh ? 1 : 0;
  char name[8]; guardKeyName(name, value.id);
  return prefs_.putBytes(name, &rec, sizeof(rec)) == sizeof(rec);
}

bool ConfigStore::removeGuardProfile(uint16_t id) {
  if(!ready_ || !validId(id)) return false;
  char name[8]; guardKeyName(name, id); prefs_.remove(name); return true;
}
