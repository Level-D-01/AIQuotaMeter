/*
 * AI Quota Meter — foundation firmware (v0.1).
 * Waveshare ESP32-S3-RLCD-4.2: ST7305 1-bit display, PCF85063, SHTC3, battery ADC, BOOT/KEY.
 *
 * This first slice deliberately boots without Wi-Fi or credentials. It proves the display
 * path and presents live local time/environment/battery while cloud fields stay honest.
 */
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>
#include <cstdlib>
#include <esp_err.h>
#include <driver/gpio.h>
#include <sys/time.h>
#include <new>
#include <lvgl.h>

#include "app_state.h"
#include "alert_audio.h"
#include "balance_guard.h"
#include "money_utils.h"
#include "board.h"
#include "config.h"
#include "config_store.h"
#include "display_st7305.h"
#include "history_log.h"
#include "network_service.h"
#include "photo_service.h"
#include "serial_console.h"
#include "ui.h"

static Board g_board;
static St7305 g_panel;
static Ui g_ui;
static AppModel g_model;
static ConfigStore g_store;
static NetworkService g_net;
static SerialConsole g_console;
static HistoryLog g_log;
static PhotoService g_photo;
static AlertAudio g_audio;
static guardlogic::BalanceGuard* g_guard = nullptr;
static uint32_t g_guardSavedRevision = 0;
static AppConfig g_config;
static bool g_systemTimeSeeded = false;
static uint32_t g_lastTickMs = 0;
static uint32_t g_lastClockReadMs = 0;
static uint32_t g_lastEnvReadMs = 0;
static uint32_t g_lastEnvLogMs = 0;
static bool g_envHistoryLoaded = false;
static uint32_t g_envHistoryRetryAt = 0;
static uint32_t g_lastBatteryReadMs = 0;
static uint32_t g_lastHeartbeatMs = 0;
static uint32_t g_lastFrameSeen = 0;
static uint32_t g_lastLoopStartMs = 0;
static uint32_t g_maxLoopGapMs = 0;
static bool g_rtcWasValid = false;
static bool g_otaVerifyPending = false;
static uint32_t g_otaVerifyAtMs = 0;

// OTA rollback deferral lives in rollback_hook.cpp (C linkage) so the Arduino
// prototype generator cannot give this IDF callback C++ linkage.

// Days since 1970-01-01 from a proleptic Gregorian civil date (Howard Hinnant's algorithm).
static int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

static void updateLocalClock(AppModel& m) {
  RtcTime utc{};
  const bool wasValid = g_rtcWasValid;
  if(!g_board.readRtcUtc(utc)) {
    m.timeValid = false;
    if(wasValid) Serial.printf("[clock] RTC not valid: %s\n", g_board.lastRtcError());
    g_rtcWasValid = false;
    return;
  }
  const int64_t epoch = daysFromCivil(utc.year, utc.month, utc.day) * 86400LL + utc.hour * 3600 + utc.minute * 60 + utc.second;
  // RTC stores UTC. Local wall time is derived with the user-selected fixed UTC offset (default +08:00).
  const time_t local = static_cast<time_t>(epoch + static_cast<int64_t>(g_config.tzOffsetMinutes) * 60LL);
  struct tm lt{};
  gmtime_r(&local, &lt);
  m.year = lt.tm_year + 1900; m.month = lt.tm_mon + 1; m.day = lt.tm_mday;
  m.hour = lt.tm_hour; m.minute = lt.tm_min; m.second = lt.tm_sec; m.weekday = lt.tm_wday;
  if(!g_systemTimeSeeded) {
    struct timeval tv{}; tv.tv_sec = static_cast<time_t>(epoch); tv.tv_usec = 0;
    settimeofday(&tv, nullptr);
    g_systemTimeSeeded = true;
  }
  m.timeValid = true;
  if(!wasValid) Serial.printf("[clock] RTC valid: %04d-%02d-%02d %02d:%02d:%02d UTC\n", utc.year, utc.month, utc.day, utc.hour, utc.minute, utc.second);
  g_rtcWasValid = true;
}

struct ButtonScanner {
  struct State {
    int pin = -1;
    bool raw = false;
    bool stable = false;
    uint32_t changedMs = 0;
    uint32_t pressedMs = 0;
    bool longSent = false;
  };
  State key{}, boot{};

  void begin() {
    gpio_config_t io{};
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type = GPIO_INTR_DISABLE;
    io.pin_bit_mask = (1ULL << cfg::kBootPin) | (1ULL << cfg::kKeyPin);
    gpio_config(&io);
    key.pin = cfg::kKeyPin; boot.pin = cfg::kBootPin;
    key.raw = key.stable = (gpio_get_level(static_cast<gpio_num_t>(key.pin)) == 0);
    boot.raw = boot.stable = (gpio_get_level(static_cast<gpio_num_t>(boot.pin)) == 0);
    // A key held through reset is never turned into a click or a long-press.
    key.longSent = key.stable;
    boot.longSent = boot.stable;
    key.changedMs = boot.changedMs = millis();
  }

  // Returns true if a new level was accepted. The initial low level at reset is never an event.
  bool sample(State& s, bool& released, bool& longPressed, uint32_t now) {
    const bool pressed = gpio_get_level(static_cast<gpio_num_t>(s.pin)) == 0;
    if(pressed != s.raw) { s.raw = pressed; s.changedMs = now; }
    if(now - s.changedMs < cfg::kDebounceMs || s.raw == s.stable) return false;
    s.stable = s.raw;
    if(s.stable) { s.pressedMs = now; s.longSent = false; }
    else { released = !s.longSent; longPressed = false; }
    return true;
  }

  KeyEvent poll(uint32_t now) {
    bool released = false, ignored = false;
    sample(key, released, ignored, now);
    if(released) return KeyEvent::KeyShort;
    if(key.stable && !key.longSent && now - key.pressedMs >= cfg::kLongPressMs) { key.longSent = true; return KeyEvent::KeyLong; }
    released = false;
    sample(boot, released, ignored, now);
    if(released) return KeyEvent::BootShort;
    if(boot.stable && !boot.longSent && now - boot.pressedMs >= cfg::kLongPressMs) { boot.longSent = true; return KeyEvent::BootLong; }
    return KeyEvent::None;
  }
} g_buttons;

static void serviceFastClock(uint32_t now) {
  if(now - g_lastClockReadMs >= 250) {
    g_lastClockReadMs = now;
    updateLocalClock(g_model);
  }
}

static uint32_t envSampleEpoch() {
  const time_t now = time(nullptr);
  return (now >= static_cast<time_t>(1767225600LL) && static_cast<uint64_t>(now) <= 0xffffffffULL) ? static_cast<uint32_t>(now) : 0;
}

static void serviceEnvironment(uint32_t now) {
  if(g_lastEnvReadMs != 0 && now - g_lastEnvReadMs < cfg::kEnvironmentPeriodMs) return;
  g_lastEnvReadMs = now;
  float t = 0.0f, rh = 0.0f;
  const bool ok = g_board.readEnvironment(t, rh);
  const bool logDue = g_lastEnvLogMs == 0 || now - g_lastEnvLogMs >= cfg::kEnvironmentLogPeriodMs;
  if(ok) {
    g_model.tempC = t; g_model.humidity = rh; g_model.envValid = true;
    Serial.printf("[env] T=%.1f C RH=%.1f %%\n", t, rh);
    if(logDue) {
      g_lastEnvLogMs = now;
      const uint32_t epoch = envSampleEpoch();
      g_log.logEnvironment(true, epoch, t, rh);
      if(epoch != 0) { EnvSample s; s.epoch = epoch; s.tempDeci = static_cast<int16_t>(lroundf(t * 10.0f)); s.rhDeci = static_cast<uint16_t>(lroundf(rh * 10.0f)); if(g_model.envHistory) g_model.envHistory->push(s); }
    }
  } else {
    g_model.envValid = false; Serial.println("[env] SHTC3 read failed");
    if(logDue) { g_lastEnvLogMs = now; g_log.logEnvironment(false, 0, 0.0f, 0.0f); }
  }
}

static void serviceBattery(uint32_t now) {
  if(g_lastBatteryReadMs != 0 && now - g_lastBatteryReadMs < cfg::kBatteryPeriodMs) return;
  g_lastBatteryReadMs = now;
  float v = 0.0f; int pct = -1;
  const bool ok = g_board.readBattery(v, pct);
  if(ok) { g_model.batteryVolts = v; g_model.batteryPercent = pct; g_model.batteryValid = true; Serial.printf("[battery] V=%.3f V ~%d%% (voltage curve, not a fuel gauge)\n", v, pct); }
  else { g_model.batteryValid = false; g_model.batteryPercent = -1; Serial.println("[battery] no valid reading"); }
}

static void heartbeat(uint32_t now) {
  if(now - g_lastHeartbeatMs < 10000) return;
  g_lastHeartbeatMs = now;
  const uint32_t loopMax = g_maxLoopGapMs;
  g_maxLoopGapMs = 0;
  const uint32_t frames = g_panel.frameCount();
  Serial.printf("[heartbeat] t=%lus RTC=%s ENV=%.1fC/%.0f%% BAT=%.2fV/%d%% frames=%lu(+%lu) loopMax=%lums skipped=%lu freeHeap=%lu internalFree=%lu psramFree=%lu\n",
                static_cast<unsigned long>(now / 1000), g_model.timeValid ? "valid" : "invalid", g_model.tempC, g_model.humidity,
                g_model.batteryVolts, g_model.batteryPercent, static_cast<unsigned long>(frames), static_cast<unsigned long>(frames - g_lastFrameSeen),
                static_cast<unsigned long>(loopMax), static_cast<unsigned long>(g_panel.skipCount()), static_cast<unsigned long>(ESP.getFreeHeap()),
                static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
  Serial.printf("[heartbeat-io] wifiCfg=%d wifiUp=%d dsState=%d xxState=%d\n", static_cast<int>(g_model.wifiConfigured), static_cast<int>(g_model.wifiConnected), static_cast<int>(g_model.deepseek.state), static_cast<int>(g_model.xixiapi.state));
  g_lastFrameSeen = frames;
}

static void resetUnconfigured(BalanceModel& b) {
  b.state = ProviderState::NotConfigured;
  b.usable = true;
  snprintf(b.amount, sizeof(b.amount), "--");
  b.currency[0] = '\0'; b.updated[0] = '\0'; b.fetchedAt = 0; b.numeric = false; b.amountMicros = 0;
}

static BalanceModel& slotModel(int slot) { return slot == 0 ? g_model.deepseek : g_model.xixiapi; }

static void resetWaiting(BalanceModel& b) {
  b.state = ProviderState::Idle; b.usable = true;
  snprintf(b.amount, sizeof(b.amount), "--"); b.currency[0] = '\0'; b.updated[0] = '\0'; b.fetchedAt = 0; b.numeric = false; b.amountMicros = 0;
}

static void syncSlotsFromConfig(bool reloadBalance) {
  for(int slot = 0; slot < 2; ++slot) {
    g_model.slots[slot].provider = g_config.slotProvider[slot];
    g_model.slots[slot].profileId = g_config.slotProfileId[slot];
    memcpy(g_model.slots[slot].alias, g_config.slotLabel[slot], sizeof(g_model.slots[slot].alias));
    g_model.slots[slot].alias[sizeof(g_model.slots[slot].alias) - 1] = '\0';
    BalanceModel& b = slotModel(slot);
    if(!g_config.slotReady(slot)) { resetUnconfigured(b); continue; }
    if(reloadBalance) {
      BalanceModel cached;
      if(g_store.loadBalance(g_config.slotProfileId[slot], cached)) b = cached; else resetWaiting(b);
    }
  }
}

static uint32_t guardEpochNow(bool& valid) {
  const time_t now = time(nullptr);
  valid = g_model.timeValid && now >= static_cast<time_t>(1767225600LL) && static_cast<uint64_t>(now) <= 0xffffffffULL;
  return valid ? static_cast<uint32_t>(now) : 0;
}

static void copySavedGuardProfile(guardlogic::Profile& dst, const guardlogic::Profile& src) {
  dst.rule = src.rule;
  dst.activeMask = src.activeMask; dst.ackedMask = src.ackedMask; dst.soundedMask = src.soundedMask;
  memcpy(dst.lastSoundEpoch, src.lastSoundEpoch, sizeof(dst.lastSoundEpoch));
  dst.lastAlertEpoch = src.lastAlertEpoch; dst.freshEpoch = src.freshEpoch; dst.hasFresh = src.hasFresh;
}

static void syncGuardConfig() {
  if(!g_guard) return;
  AccountInfo arr[kMaxAccountProfiles]; const size_t n = g_store.listAccounts(arr, kMaxAccountProfiles);
  for(size_t i = g_guard->profileCount(); i > 0; --i) {
    const uint16_t id = g_guard->profileAt(i - 1)->id; AccountInfo tmp;
    if(!g_store.getAccount(id, tmp)) g_guard->removeProfile(id);
  }
  for(size_t i = 0; i < n; ++i) {
    guardlogic::Profile* p = g_guard->ensureProfile(arr[i].id); if(!p) continue;
    if(p->rule.enabled == false && p->activeMask == 0 && !p->hasFresh) {
      guardlogic::Profile saved; if(g_store.loadGuardProfile(arr[i].id, saved)) copySavedGuardProfile(*p, saved);
      BalanceModel cached; if(g_store.loadBalance(arr[i].id, cached) && cached.fetchedAt >= 1767225600u) {
        if(!p->hasFresh || cached.fetchedAt > p->freshEpoch) { p->hasFresh = true; p->freshEpoch = cached.fetchedAt; }
      }
    }
  }
  bool bound[kMaxAccountProfiles + 1]{};
  for(int slot = 0; slot < 2; ++slot) if(g_config.slotReady(slot) && g_config.slotProfileId[slot] <= kMaxAccountProfiles) bound[g_config.slotProfileId[slot]] = true;
  bool tv = false; const uint32_t nowE = guardEpochNow(tv);
  for(size_t i = 0; i < g_guard->profileCount(); ++i) { guardlogic::Profile* p = g_guard->profileAt(i); g_guard->setMonitored(p->id, bound[p->id], nowE); }
  g_audio.setVolume(g_guard->settings().volume);
}

static void initGuardEngine() {
  if(g_guard) return;
  g_guard = static_cast<guardlogic::BalanceGuard*>(heap_caps_calloc(1, sizeof(guardlogic::BalanceGuard), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if(!g_guard) g_guard = static_cast<guardlogic::BalanceGuard*>(calloc(1, sizeof(guardlogic::BalanceGuard)));
  if(!g_guard) { Serial.println("[guard] allocation failed"); return; }
  new (g_guard) guardlogic::BalanceGuard();
  guardlogic::Settings s; if(g_store.loadGuardSettings(s)) g_guard->setSettings(s);
  syncGuardConfig();
  bool tv = false; const uint32_t nowE = guardEpochNow(tv);
  const size_t restored = tv ? g_log.loadGuardSamples(*g_guard, nowE) : 0;
  g_audio.setVolume(g_guard->settings().volume);
  g_guardSavedRevision = g_guard->revision();
  Serial.printf("[guard] ready profiles=%u trendSamplesLoaded=%u autoSound=%d quiet=%d volume=%u repeat=%u\n",
                static_cast<unsigned>(g_guard->profileCount()), static_cast<unsigned>(restored),
                g_guard->settings().autoSound ? 1 : 0, g_guard->settings().quietEnabled ? 1 : 0,
                static_cast<unsigned>(g_guard->settings().volume), static_cast<unsigned>(g_guard->settings().repeatMinutes));
}

static bool persistGuardNow() {
  if(!g_guard) return false;
  bool ok = g_store.saveGuardSettings(g_guard->settings());
  const size_t n = g_guard->profileCount();
  for(size_t i = 0; i < n; ++i) {
    const guardlogic::Profile* p = g_guard->profileAt(i); AccountInfo ai;
    const bool saved = g_store.getAccount(p->id, ai) ? g_store.saveGuardProfile(*p) : g_store.removeGuardProfile(p->id);
    ok = ok && saved;
  }
  g_guardSavedRevision = g_guard->revision();
  return ok;
}

static AlertAudio::Pattern audioPatternForReason(uint8_t reason) {
  switch(reason) {
    case guardlogic::LowBalance: return AlertAudio::LowBalance;
    case guardlogic::LowRunway: return AlertAudio::LowRunway;
    case guardlogic::Auth: case guardlogic::Unavailable: return AlertAudio::Auth;
    default: return AlertAudio::Stale;
  }
}

static void refreshGuardModel(bool timeValid, uint32_t nowEpoch) {
  for(int slot = 0; slot < 2; ++slot) {
    SlotGuardModel info{};
    const uint16_t id = g_model.slots[slot].profileId;
    if(g_guard && id != 0) {
      if(const guardlogic::Profile* p = g_guard->findProfile(id)) info.activeMask = p->activeMask;
      const guardlogic::TrendResult tr = g_guard->trend(id, nowEpoch, timeValid, g_config.pollSeconds);
      info.trendValid = tr.valid; info.trendInfinite = tr.infinite; info.trendReason = tr.reason;
      info.dailyBurnMicros = tr.dailyBurnMicros; info.daysLeftMilli = tr.daysLeftMilli; info.coveredSeconds = tr.coveredSeconds;
      if(const guardlogic::TrendSeries* s = g_guard->findTrend(id)) snprintf(info.trendCurrency, sizeof(info.trendCurrency), "%s", s->currency);
      else snprintf(info.trendCurrency, sizeof(info.trendCurrency), "%s", slotModel(slot).currency);
    }
    g_model.guardSlot[slot] = info;
  }
}

static void serviceGuard(uint32_t nowMs) {
  if(!g_guard) return;
  bool tv = false; const uint32_t nowE = guardEpochNow(tv);
  const guardlogic::Settings& gs = g_guard->settings();
  g_audio.setVolume(gs.volume);
  g_guard->tick(nowE, nowMs, tv, g_config.pollSeconds);
  guardlogic::Event ev;
  while(g_guard->popEvent(ev)) {
    const char* action = ev.kind == guardlogic::EvTrigger ? "trigger" : (ev.kind == guardlogic::EvAck ? "ack" : (ev.kind == guardlogic::EvClear ? "clear" : "event"));
    g_log.logAlert(ev.profileId, action, ev.mask, nowE, -1);
  }
  const guardlogic::SoundDue due = g_guard->soundDue(tv, nowE, nowMs);
  if(due.due) {
    int localMinute = 0;
    if(tv) { int64_t lm = (static_cast<int64_t>(nowE) + static_cast<int64_t>(g_config.tzOffsetMinutes) * 60LL) % 86400LL; if(lm < 0) lm += 86400LL; localMinute = static_cast<int>(lm / 60); }
    const bool quiet = guardlogic::isQuiet(gs, localMinute, tv);
    if(gs.autoSound && !quiet && g_audio.available() && gs.volume > 0) {
      if(g_audio.play(audioPatternForReason(due.reason))) {
        g_guard->markDueSounded(tv, nowE, nowMs);
        g_log.logAlert(due.profileId, due.reminder ? "reminder" : "sound", due.bit, nowE, static_cast<int>(due.reason));
      }
    }
  }
  refreshGuardModel(tv, nowE);
  if(g_guard->revision() != g_guardSavedRevision) {
    const bool ok = persistGuardNow();
    if(!ok) Serial.println("[guard] state save failed");
  }
}

static void reloadConfigFromStore() {
  g_config = g_store.load();
  syncPreferenceModel();
  g_model.wifiConfigured = g_config.wifiReady();
  g_model.wifiConnected = false;
  syncSlotsFromConfig(true);
  g_photo.setInterval(g_config.frameIntervalSeconds);
  g_log.setTimezone(g_config.tzOffsetMinutes);
  syncGuardConfig();
}

static void syncPreferenceModel() {
  g_model.animationsEnabled = g_config.animationsEnabled;
  g_model.language = g_config.language;
  g_model.tzOffsetMinutes = g_config.tzOffsetMinutes;
  g_model.pollSeconds = g_config.pollSeconds;
  g_model.photoUiMode = g_config.photoUiMode;
}

static void applySettingsAction(SettingsAction action) {
  if(action == SettingsAction::None) return;
  bool changed = false;
  switch(action) {
    case SettingsAction::ToggleAnimations:
      g_config.animationsEnabled = !g_config.animationsEnabled; changed = true; break;
    case SettingsAction::ToggleLanguage:
      g_config.language = g_config.language ? 0 : 1; changed = true; break;
    case SettingsAction::TogglePhotoUi:
      g_config.photoUiMode = g_config.photoUiMode ? 0 : 1; changed = true; break;
    case SettingsAction::TimezonePlus:
      g_config.tzOffsetMinutes = static_cast<int16_t>(g_config.tzOffsetMinutes + 30);
      if(g_config.tzOffsetMinutes > 840) g_config.tzOffsetMinutes = -720;
      changed = true; break;
    case SettingsAction::TimezoneMinus:
      g_config.tzOffsetMinutes = static_cast<int16_t>(g_config.tzOffsetMinutes - 30);
      if(g_config.tzOffsetMinutes < -720) g_config.tzOffsetMinutes = 840;
      changed = true; break;
    case SettingsAction::PollNext: {
      static const uint32_t kOptions[] = {300, 600, 900, 1800, 3600};
      uint32_t next = kOptions[0]; bool found = false;
      for(uint32_t i = 0; i < 5; ++i) if(kOptions[i] == g_config.pollSeconds) { next = kOptions[(i + 1) % 5]; found = true; break; }
      if(!found) next = 900;
      g_config.pollSeconds = next; changed = true;
      break;
    }
    default: break;
  }
  if(!changed) return;
  syncPreferenceModel();
  const bool saved = (action == SettingsAction::TogglePhotoUi)
      ? g_store.savePhotoUiMode(g_config.photoUiMode)
      : g_store.savePreferences(g_config.animationsEnabled, g_config.language, g_config.tzOffsetMinutes, g_config.pollSeconds);
  if(action == SettingsAction::TimezonePlus || action == SettingsAction::TimezoneMinus) updateLocalClock(g_model);
  if(action == SettingsAction::PollNext) g_net.reconfigure(g_config);
  Serial.printf("[cfg] settings anim=%d lang=%u tz=%d poll=%us photo_ui=%u saved=%d\n", static_cast<int>(g_config.animationsEnabled), static_cast<unsigned>(g_config.language), static_cast<int>(g_config.tzOffsetMinutes), static_cast<unsigned>(g_config.pollSeconds), static_cast<unsigned>(g_config.photoUiMode), static_cast<int>(saved));
  g_log.setTimezone(g_config.tzOffsetMinutes);
  g_log.logSettings(g_config.animationsEnabled, g_config.language, g_config.tzOffsetMinutes, g_config.pollSeconds, saved);
}

static void clearAllCredentials() {
  g_audio.stop();
  const bool ok = g_store.clearCredentials();
  reloadConfigFromStore();
  g_net.reconfigure(g_config);
  Serial.printf("[cfg] credentials cleared=%d (settings kept: anim=%d lang=%u tz=%d poll=%us)\n", static_cast<int>(ok), static_cast<int>(g_config.animationsEnabled), static_cast<unsigned>(g_config.language), static_cast<int>(g_config.tzOffsetMinutes), static_cast<unsigned>(g_config.pollSeconds));
  g_log.logCredentialsCleared(ok);
}

static void applyNetEvent(const NetEvent& ev) {
  if(ev.type == NetEventType::OtaStatus) {
    g_model.otaStage = static_cast<OtaStage>(ev.otaStage); g_model.otaPercent = ev.otaPercent;
    Serial.printf("[ota-event] stage=%u percent=%u\n", static_cast<unsigned>(ev.otaStage), static_cast<unsigned>(ev.otaPercent));
    return;
  }
  if(ev.type == NetEventType::WifiState) {
    // Ignore a stale connected event from an in-flight netTask window after clear credentials.
    if(!g_model.wifiConfigured && ev.wifiConnected) return;
    g_model.wifiConfigured = ev.wifiConfigured; g_model.wifiConnected = ev.wifiConnected;
    if(!ev.wifiConfigured) g_model.wifiRssiLast = 0;
    else if(ev.wifiConnected && ev.wifiRssi < 0) g_model.wifiRssiLast = ev.wifiRssi;
    Serial.printf("[net-event] wifi configured=%d connected=%d rssi=%d\n", static_cast<int>(ev.wifiConfigured), static_cast<int>(ev.wifiConnected), static_cast<int>(ev.wifiRssi));
    g_log.logWifi(ev.wifiConfigured, ev.wifiConnected);
    return;
  }
  if(ev.type == NetEventType::TimeSync) {
    g_systemTimeSeeded = true;
    const bool ok = g_board.writeRtcUtc(static_cast<time_t>(ev.epoch));
    Serial.printf("[net-event] time sync epoch=%lld RTC write=%d\n", static_cast<long long>(ev.epoch), static_cast<int>(ok));
    updateLocalClock(g_model);
    g_log.logTimeSync(ev.epoch, ok);
    return;
  }
  if(ev.type == NetEventType::Balance) {
    if(ev.provider != 0 && ev.provider != 1) return;
    if(ev.profileId == 0 || ev.profileId != g_model.slots[ev.provider].profileId) return; // stale/unbound event
    BalanceModel& b = slotModel(ev.provider);
    if(ev.state == ProviderState::Idle) {
      // A config change/cleared Wi-Fi cancels any scheduled live refresh. If a last-good value
      // exists it must stop presenting itself as FRESH; reboot cache already loads as Stale.
      if(strcmp(b.amount, "--") == 0) b.state = ProviderState::Idle;
      else if(b.state == ProviderState::Fresh) b.state = ProviderState::Stale;
      g_store.setAccountRuntime(ev.profileId, b.state, b.usable);
      g_log.logBalance(ev.provider, ev.kind, ev.profileId, ev.profileLabel, b.state, b.usable, b.amount, b.currency, b.fetchedAt);
      return;
    }
    b.state = ev.state;
    if(ev.state == ProviderState::Fresh) {
      b.usable = ev.usable;
      strncpy(b.amount, ev.amount, sizeof(b.amount) - 1); b.amount[sizeof(b.amount) - 1] = '\0';
      strncpy(b.currency, ev.currency, sizeof(b.currency) - 1); b.currency[sizeof(b.currency) - 1] = '\0';
      strncpy(b.updated, ev.updated, sizeof(b.updated) - 1); b.updated[sizeof(b.updated) - 1] = '\0';
      b.fetchedAt = static_cast<uint32_t>(time(nullptr));
      int64_t micros = 0; const bool numeric = moneyutil::parse(ev.amount, micros) && micros >= 0;
      b.numeric = numeric; b.amountMicros = numeric ? micros : 0;
      g_store.saveBalance(ev.profileId, b);
      if(g_guard) { bool tv = false; const uint32_t nowE = guardEpochNow(tv); g_guard->onFresh(ev.profileId, nowE, tv, micros, numeric, ev.usable, ev.currency, g_config.pollSeconds); }
    } else if(ev.state == ProviderState::NotConfigured) { resetUnconfigured(b); }
    // Fetching and failure states deliberately keep the last successful amount visible.
    g_store.setAccountRuntime(ev.profileId, b.state, b.usable);
    g_log.logBalance(ev.provider, ev.kind, ev.profileId, ev.profileLabel, b.state, b.usable, b.amount, b.currency, b.fetchedAt);
    if(g_guard && ev.state == ProviderState::AuthError) { bool tv = false; const uint32_t nowE = guardEpochNow(tv); g_guard->onAuthError(ev.profileId, nowE); }
    return;
  }
}

static bool otaRunningPendingVerify() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  return running && esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

static void otaRollbackNow(const char* reason) {
  if(!otaRunningPendingVerify()) return;
  Serial.printf("[ota] new-firmware self-test failed: %s; rolling back previous firmware\n", reason);
  const esp_err_t e = esp_ota_mark_app_invalid_rollback_and_reboot();
  Serial.printf("[ota] invalid-rollback request=%s; restarting\n", esp_err_to_name(e));
  delay(300);
  ESP.restart();
  while(true) delay(1000);
}

static void otaScheduleBootValidation(bool healthy) {
  if(!otaRunningPendingVerify()) return;
  if(!healthy) { otaRollbackNow("core selftest"); return; }
  g_otaVerifyPending = true;
  g_otaVerifyAtMs = millis() + 3000;
  Serial.println("[ota] new firmware core selftest passed; will mark valid after 3s stable run");
}

void setup() {
  // HWCDC defaults to a 256-byte RX queue; a single 384-byte file chunk arrives as a
  // larger JSON line. Enlarge it before begin() so a UI refresh cannot overrun RX.
  Serial.setRxBufferSize(4096);
  Serial.begin(115200);
  // HWCDC otherwise blocks up to ~20 x 100 ms per print when the USB host is
  // enumerated but not draining the CDC IN endpoint (port closed/idle).
  // A zero TX timeout turns that backpressure into a bounded short write and
  // lets the UI/timer loop keep running; dropped debug lines are acceptable.
  Serial.setTxTimeoutMs(0);
  delay(100);
  Serial.printf("\n\nAIQuotaMeter v%s | reset=%d | chip=%s rev=%d | cores=%d\n", cfg::kFirmwareVersion, static_cast<int>(esp_reset_reason()), ESP.getChipModel(), ESP.getChipRevision(), ESP.getChipCores());
  Serial.printf("[boot] flash=%lu MB psram=%lu MB\n", static_cast<unsigned long>(ESP.getFlashChipSize() / (1024 * 1024)), static_cast<unsigned long>(ESP.getPsramSize() / (1024 * 1024)));
  const bool parserOk = NetworkService::runParserSelfTests();
  Serial.printf("[boot] parser selftest=%d\n", static_cast<int>(parserOk));

  g_buttons.begin();
  const bool boardOk = g_board.begin();
  const bool audioOk = boardOk && g_audio.begin(g_board.i2cBusHandle());
  Serial.printf("[boot] alert audio=%d (output-only ES8311)\n", audioOk ? 1 : 0);
  const bool panelOk = g_panel.begin();
  Serial.printf("[boot] board=%d panel=%d te=%u ms\n", static_cast<int>(boardOk), static_cast<int>(panelOk), static_cast<unsigned>(g_panel.lastTePeriodMs()));
  if(!panelOk) { Serial.println("[boot] ST7305 init failed; staying in fault state"); otaRollbackNow("panel init"); return; }
  const bool uiOk = g_ui.begin(&g_panel);
  Serial.printf("[boot] ui=%d freeHeap=%lu internalFree=%lu psramFree=%lu\n", static_cast<int>(uiOk), static_cast<unsigned long>(ESP.getFreeHeap()), static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
  if(!uiOk) { otaRollbackNow("UI init"); return; }

  const bool storeOk = g_store.begin();
  g_config = g_store.load();
  g_model.wifiConfigured = g_config.wifiReady();
  g_model.wifiConnected = false;
  syncPreferenceModel();
  syncSlotsFromConfig(true);

  g_log.setTimezone(g_config.tzOffsetMinutes);
  if(!g_log.begin()) Serial.println("[log] worker did not start");
  if(!g_photo.begin(&g_log, &g_ui)) Serial.println("[photo] frame buffer allocation failed");
  g_photo.setInterval(g_config.frameIntervalSeconds);
  // Keep the 12-hour (11.5 KiB) sample ring out of internal RAM for TLS/OTA headroom.
  g_model.envHistory = static_cast<EnvHistoryModel*>(heap_caps_calloc(1, sizeof(EnvHistoryModel), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if(!g_model.envHistory) g_model.envHistory = static_cast<EnvHistoryModel*>(calloc(1, sizeof(EnvHistoryModel)));
  if(!g_model.envHistory) Serial.println("[envlog] history allocation failed");

  // First sample before the first paint so the dashboard does not flash placeholders needlessly.
  updateLocalClock(g_model);
  serviceEnvironment(millis());
  serviceBattery(millis());
  // Give the TF worker a short moment so recent balance Fresh records can seed the trend ring before netTask starts.
  { const uint32_t waitStart = millis(); while(!g_log.sdMounted() && millis() - waitStart < 500) delay(10); }
  initGuardEngine();
  g_log.logBoot(static_cast<int>(esp_reset_reason()), ESP.getFreeHeap(),
                g_config.wifiReady(), g_store.hasProvider(kProviderDeepSeek), g_store.hasProvider(kProviderXixiapi),
                g_config.animationsEnabled, g_config.language, g_config.tzOffsetMinutes, g_config.pollSeconds);
  g_ui.update(g_model);
  g_lastTickMs = millis();
  g_lastHeartbeatMs = millis();

  const bool netOk = g_net.begin(g_config);
  if(!netOk) Serial.println("[net] worker did not start");
  g_console.begin(&g_store, &g_net, &g_board, &g_ui, &g_log, &g_photo, &g_audio, g_guard);
  Serial.println("[cfg] USB console ready. Type help for provisioning commands.");
  otaScheduleBootValidation(parserOk && boardOk && panelOk && uiOk && storeOk && netOk);
  g_lastLoopStartMs = millis();
  g_maxLoopGapMs = 0;
}

void loop() {
  const uint32_t now = millis();
  const uint32_t loopGap = now - g_lastLoopStartMs;
  if(loopGap > g_maxLoopGapMs) g_maxLoopGapMs = loopGap;
  g_lastLoopStartMs = now;
  lv_tick_inc(now - g_lastTickMs);
  g_lastTickMs = now;
  g_ui.tick(now);

  const KeyEvent ev = g_buttons.poll(now);
  if(ev != KeyEvent::None) {
    Serial.printf("[key] event=%d at %lu ms\n", static_cast<int>(ev), static_cast<unsigned long>(now));
    g_log.logKey(ev);
    if(g_guard) { bool tv = false; const uint32_t nowE = guardEpochNow(tv); if(g_guard->ackAll(tv, nowE) > 0) { g_audio.stop(); Serial.println("[guard] acknowledged by key"); } }
    g_ui.handleKey(ev);
  }

  applySettingsAction(g_ui.takeSettingsAction());
  if(g_ui.takeClearCredentialsRequest()) clearAllCredentials();

  // Consume UI refresh intent here: the UI only queues flags; netTask owns radio/TLS.
  // BOOT in a provider detail refreshes that provider; BOOT long refreshes both.
  if(g_ui.takeRefreshRequest(true)) {
    g_net.requestRefresh(3);
  } else if(g_ui.takeRefreshRequest(false)) {
    g_net.requestRefresh(g_ui.focusDeepSeek() ? 1 : 2);
  }

  // Photo frame main-page requests are serviced synchronously from SD using the shared lock.
  if(g_ui.takeEnterPhotoRequest()) g_photo.enter(now);
  if(g_ui.takePhotoPrevRequest()) g_photo.previous(now);
  if(g_ui.takePhotoNextRequest()) g_photo.next(now);
  if(g_ui.takePhotoPauseRequest()) g_photo.togglePause(now);
  g_photo.service(now);

  serviceFastClock(now);
  serviceEnvironment(now);
  serviceBattery(now);
  g_console.poll();
  if(g_ui.takeConfigReloadRequest()) {
    reloadConfigFromStore();
    g_net.reconfigure(g_config);
    Serial.println("[cfg] config reloaded for host/profile change");
  }
  if(g_ui.takeEnvironmentReloadRequest()) { g_envHistoryLoaded = false; g_envHistoryRetryAt = 0; }
  if(g_ui.isEnvironmentPage() && !g_envHistoryLoaded && static_cast<int32_t>(now - g_envHistoryRetryAt) >= 0) {
    if(!g_model.envHistory) { g_envHistoryLoaded = true; } else if(g_log.loadEnvHistory(*g_model.envHistory)) {
      // Keep the live sample visible if the queued boot record was not on TF yet.
      const uint32_t epoch = envSampleEpoch();
      if(g_model.envValid && epoch != 0) {
        const bool newer = g_model.envHistory->count == 0 || static_cast<int32_t>(epoch - g_model.envHistory->at(g_model.envHistory->count - 1).epoch) > 0;
        if(newer) { EnvSample s; s.epoch = epoch; s.tempDeci = static_cast<int16_t>(lroundf(g_model.tempC * 10.0f)); s.rhDeci = static_cast<uint16_t>(lroundf(g_model.humidity * 10.0f)); g_model.envHistory->push(s); }
      }
      g_envHistoryLoaded = true;
      Serial.printf("[envlog] loaded %u samples from TF\n", static_cast<unsigned>(g_model.envHistory->count));
    } else g_envHistoryRetryAt = now + 500;
  }
  NetEvent netEv;
  const uint32_t currentConfigVersion = g_net.version();
  while(g_net.popEvent(netEv)) {
    // A fetch started before a credential/config change must not repaint or repopulate after it.
    if(netEv.configVersion != currentConfigVersion) continue;
    applyNetEvent(netEv);
  }
  serviceGuard(now);
  g_ui.update(g_model);
  if(!g_ui.isPhotoImageMode()) lv_timer_handler();
  heartbeat(now);
  if(g_otaVerifyPending && static_cast<int32_t>(now - g_otaVerifyAtMs) >= 0) {
    g_otaVerifyPending = false;
    const esp_err_t oe = esp_ota_mark_app_valid_cancel_rollback();
    Serial.printf("[ota] 3s runtime selftest complete; mark valid=%s\n", esp_err_to_name(oe));
  }
  delay(cfg::kIdleFrameDelayMs);
}
