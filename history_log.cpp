#include "history_log.h"
#include "config.h"
#include "money_utils.h"
#include <cstdio>
#include <sys/stat.h>
#include <esp_err.h>
#include <esp_vfs_fat.h>
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"
#include "sdmmc_cmd.h"
#include <cstring>
#include <ctime>
#include <cmath>
#include <cstdlib>
#include <esp_heap_caps.h>

namespace {
constexpr const char* kMount = "/sdcard";
constexpr const char* kDir = "/sdcard/ai-dash";
constexpr const char* kCurrent = "/sdcard/ai-dash/history.log";
constexpr const char* kOld = "/sdcard/ai-dash/history.1.log";
constexpr uint32_t kSegmentBytes = 5u * 1024u * 1024u; // 2 x 5 MiB = 10 MiB total
constexpr uint32_t kMinEpoch = 1767225600u; // 2026-01-01; older means RTC was never trusted
constexpr int kQueueDepth = 64;
constexpr uint32_t kMountRetryMs = 15000;
constexpr const char* kQaPad = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

const char* stateName(ProviderState s) {
  switch(s) {
    case ProviderState::Idle: return "idle";
    case ProviderState::Fetching: return "fetching";
    case ProviderState::Fresh: return "fresh";
    case ProviderState::Stale: return "stale";
    case ProviderState::AuthError: return "auth_error";
    case ProviderState::ProtocolError: return "protocol_error";
    case ProviderState::NetworkError: return "network_error";
    default: return "not_configured";
  }
}

const char* keyName(KeyEvent ev) {
  switch(ev) {
    case KeyEvent::KeyShort: return "key_short";
    case KeyEvent::KeyLong: return "key_long";
    case KeyEvent::BootShort: return "boot_short";
    case KeyEvent::BootLong: return "boot_long";
    default: return "none";
  }
}

// Labels are UTF-8 text. Keep non-ASCII bytes (JSON allows UTF-8), only neutralising quotes/backslashes/control bytes.
void safeLabelText(char* out, size_t cap, const char* in) {
  if(!out || cap == 0) return;
  size_t n = 0;
  if(in) for(const char* p = in; *p && n + 1 < cap; ++p) { const unsigned char c = static_cast<unsigned char>(*p); out[n++] = (c < 0x20 || c == 0x7f || c == '"' || c == '\\') ? '_' : static_cast<char>(c); }
  out[n] = '\0';
}
void safeToken(char* out, size_t cap, const char* in) {
  if(!out || cap == 0) return;
  size_t n = 0;
  if(in) for(const char* p = in; *p && n + 1 < cap; ++p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    out[n++] = (c >= 33 && c <= 126) ? static_cast<char>(c) : '_';
  }
  out[n] = '\0';
}
} // namespace

bool HistoryLog::begin() {
  if(task_) return true;
  if(!queue_) queue_ = xQueueCreate(kQueueDepth, sizeof(Record));
  if(!fsLock_) fsLock_ = xSemaphoreCreateMutex();
  if(!queue_ || !fsLock_) return false;
  return xTaskCreatePinnedToCore(taskEntry, "historyLog", 8192, this, 1, &task_, 0) == pdPASS;
}

void HistoryLog::taskEntry(void* arg) { static_cast<HistoryLog*>(arg)->taskLoop(); }

bool HistoryLog::sdLock(uint32_t timeoutMs) {
  if(!fsLock_ || !mounted_.load()) return false;
  if(xSemaphoreTake(fsLock_, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return false;
  if(!mounted_.load()) { xSemaphoreGive(fsLock_); return false; }
  if(file_) { fflush(file_); fclose(file_); file_ = nullptr; }
  return true;
}

void HistoryLog::sdUnlock() {
  if(fsLock_) xSemaphoreGive(fsLock_);
}

void HistoryLog::unmountLocked(bool ioError) {
  if(file_) { fclose(file_); file_ = nullptr; }
  if(card_) { esp_vfs_fat_sdcard_unmount(kMount, card_); card_ = nullptr; }
  mounted_.store(false);
  if(ioError) Serial.println("[log] TF write/mount lost; queue will drop and retry");
}

bool HistoryLog::mountLocked() {
  if(mounted_.load()) return true;
  // Follow the verified 06_SD_Card path: SDMMC 1-bit on CLK=38, CMD=21, D0=39.
  // The tested low-level mount does not set the Arduino wrapper's 1-bit host flag.
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 1;
  slot.clk = GPIO_NUM_38; slot.cmd = GPIO_NUM_21; slot.d0 = GPIO_NUM_39;
  esp_vfs_fat_sdmmc_mount_config_t mc = {};
  mc.format_if_mount_failed = false;
  mc.max_files = 4;
  mc.allocation_unit_size = 16 * 1024 * 3;
  card_ = nullptr;
  esp_err_t ret = esp_vfs_fat_sdmmc_mount(kMount, &host, &slot, &mc, &card_);
  if(ret != ESP_OK) {
    Serial.printf("[log] TF mount failed: %s (0x%x)\n", esp_err_to_name(ret), static_cast<unsigned>(ret));
    card_ = nullptr; mounted_.store(false); return false;
  }
  struct stat st{};
  if(stat(kDir, &st) != 0) {
    if(mkdir(kDir, 0775) != 0) { esp_vfs_fat_sdcard_unmount(kMount, card_); card_ = nullptr; mounted_.store(false); return false; }
  } else if(!S_ISDIR(st.st_mode)) {
    esp_vfs_fat_sdcard_unmount(kMount, card_); card_ = nullptr; mounted_.store(false); return false;
  }
  uint32_t cur = 0, old = 0;
  if(stat(kCurrent, &st) == 0) cur = static_cast<uint32_t>(st.st_size);
  if(stat(kOld, &st) == 0) old = static_cast<uint32_t>(st.st_size);
  // Recover from an oversized/tampered file while keeping the hard total cap.
  if(old > kSegmentBytes) { remove(kOld); old = 0; }
  if(cur > kSegmentBytes) { remove(kCurrent); cur = 0; }
  currentBytes_.store(cur); oldBytes_.store(old);
  file_ = fopen(kCurrent, "ab");
  if(!file_) { esp_vfs_fat_sdcard_unmount(kMount, card_); card_ = nullptr; mounted_.store(false); return false; }
  mounted_.store(true);
  Serial.printf("[log] TF mounted: current=%lu old=%lu bytes\n", static_cast<unsigned long>(cur), static_cast<unsigned long>(old));
  return true;
}
bool HistoryLog::ensureOpenLocked() {
  if(file_) return true;
  file_ = fopen(kCurrent, "ab");
  return file_ != nullptr;
}

bool HistoryLog::rotateLocked() {
  if(file_) { fflush(file_); fclose(file_); file_ = nullptr; }
  remove(kOld);
  oldBytes_.store(0);
  struct stat st{};
  if(currentBytes_.load() > 0 && stat(kCurrent, &st) == 0) {
    if(rename(kCurrent, kOld) == 0) oldBytes_.store(currentBytes_.load());
    else remove(kCurrent);
  }
  currentBytes_.store(0);
  rotations_.fetch_add(1);
  return true;
}

bool HistoryLog::writeLineLocked(const char* line, size_t len) {
  if(!line || len == 0 || len > kLineSize) return false;
  if(currentBytes_.load() + static_cast<uint32_t>(len) > kSegmentBytes) rotateLocked();
  if(!ensureOpenLocked()) return false;
  const size_t w = fwrite(line, 1, len, file_);
  if(w != len) return false;
  currentBytes_.fetch_add(static_cast<uint32_t>(w));
  return true;
}

bool HistoryLog::flushLocked() {
  if(!file_) return true;
  return fflush(file_) == 0;
}

void HistoryLog::dropQueuedLocked() {
  Record rec; while(xQueueReceive(queue_, &rec, 0) == pdTRUE) dropped_.fetch_add(1);
}

void HistoryLog::clearFilesLocked() {
  if(file_) { fflush(file_); fclose(file_); file_ = nullptr; }
  remove(kCurrent);
  remove(kOld);
  currentBytes_.store(0); oldBytes_.store(0); rotations_.store(0); dropped_.store(0);
  Record rec; while(xQueueReceive(queue_, &rec, 0) == pdTRUE) {}
  qaRemaining_.store(0);
}

void HistoryLog::processQa() {
  uint32_t budget = qaRemaining_.load();
  if(budget == 0) return;
  if(budget > 64) budget = 64;
  const uint32_t got = qaRemaining_.fetch_sub(budget);
  const uint32_t count = got < budget ? got : budget;
  xSemaphoreTake(fsLock_, portMAX_DELAY);
  bool ok = true;
  for(uint32_t i = 0; i < count && ok; ++i) {
    char line[kLineSize];
    int n = static_cast<int>(prefix(line, sizeof(line), "qa"));
    n += snprintf(line + n, sizeof(line) - n, ",\"seq\":%lu,\"data\":\"%s\"}\n", static_cast<unsigned long>(qaSeq_++), kQaPad);
    if(n >= static_cast<int>(sizeof(line))) { ok = false; break; }
    ok = writeLineLocked(line, static_cast<size_t>(n));
  }
  if(ok) ok = flushLocked();
  if(!ok) { unmountLocked(true); qaRemaining_.fetch_add(count); }
  xSemaphoreGive(fsLock_);
}

void HistoryLog::taskLoop() {
  uint32_t retryAt = 0;
  for(;;) {
    if(!mounted_.load()) {
      const uint32_t now = millis();
      if(static_cast<int32_t>(now - retryAt) >= 0) {
        xSemaphoreTake(fsLock_, portMAX_DELAY);
        const bool ok = mountLocked();
        xSemaphoreGive(fsLock_);
        if(!ok) retryAt = millis() + kMountRetryMs;
      }
      if(!mounted_.load()) {
        xSemaphoreTake(fsLock_, portMAX_DELAY); dropQueuedLocked(); xSemaphoreGive(fsLock_);
        vTaskDelay(pdMS_TO_TICKS(200));
        continue;
      }
    }
    if(clearRequested_.exchange(false)) {
      xSemaphoreTake(fsLock_, portMAX_DELAY); clearFilesLocked(); xSemaphoreGive(fsLock_);
    }
    if(flushRequested_.exchange(false)) {
      xSemaphoreTake(fsLock_, portMAX_DELAY); if(!flushLocked()) unmountLocked(true); xSemaphoreGive(fsLock_);
    }
    if(qaRemaining_.load() > 0) { processQa(); continue; }

    Record rec;
    if(xQueueReceive(queue_, &rec, pdMS_TO_TICKS(400)) == pdTRUE) {
      xSemaphoreTake(fsLock_, portMAX_DELAY);
      bool ok = mounted_.load();
      if(ok) {
        ok = writeLineLocked(rec.line, strlen(rec.line));
        int batch = 1;
        while(ok && batch < 32 && xQueueReceive(queue_, &rec, 0) == pdTRUE) {
          if(writeLineLocked(rec.line, strlen(rec.line))) ++batch;
          else { dropped_.fetch_add(1); ok = false; }
        }
        if(ok) ok = flushLocked();
      } else dropped_.fetch_add(1);
      if(!ok && mounted_.load()) unmountLocked(true);
      xSemaphoreGive(fsLock_);
    }
  }
}

size_t HistoryLog::prefix(char* out, size_t cap, const char* event) const {
  const time_t now = time(nullptr);
  const long ms = static_cast<long>(millis());
  if(now < static_cast<time_t>(kMinEpoch)) return snprintf(out, cap, "{\"ts\":null,\"ms\":%ld,\"ev\":\"%s\"", ms, event);
  const int tz = tzMinutes_.load();
  const time_t local = now + static_cast<time_t>(tz) * 60;
  struct tm tm{}; gmtime_r(&local, &tm);
  char t[24]; strftime(t, sizeof(t), "%Y-%m-%dT%H:%M:%S", &tm);
  const int a = tz < 0 ? -tz : tz;
  return snprintf(out, cap, "{\"ts\":\"%s%c%02d:%02d\",\"ms\":%ld,\"ev\":\"%s\"", t, tz < 0 ? '-' : '+', a / 60, a % 60, ms, event);
}

void HistoryLog::finishLine(char* line, int n) {
  if(n < 0 || n >= static_cast<int>(kLineSize) - 2) { dropped_.fetch_add(1); return; }
  line[n++] = '}'; line[n++] = '\n'; line[n] = '\0';
  submitLine(line);
}

void HistoryLog::submitLine(const char* line) {
  if(!queue_ || !line) { dropped_.fetch_add(1); return; }
  Record rec; strncpy(rec.line, line, sizeof(rec.line) - 1); rec.line[sizeof(rec.line) - 1] = '\0';
  if(xQueueSend(queue_, &rec, 0) != pdTRUE) dropped_.fetch_add(1);
}

void HistoryLog::logBoot(int resetReason, uint32_t freeHeap, bool wifi, bool deepseek, bool xixiapi,
                         bool animations, uint8_t language, int16_t tzMinutes, uint32_t pollSeconds) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "boot"));
  n += snprintf(line + n, sizeof(line) - n, ",\"fw\":\"%s\",\"reset\":%d,\"heap\":%lu,\"wifi\":%d,\"deepseek\":%d,\"xixiapi\":%d,\"anim\":%d,\"lang\":%u,\"tz_min\":%d,\"poll_s\":%lu",
               cfg::kFirmwareVersion, resetReason, static_cast<unsigned long>(freeHeap), wifi ? 1 : 0, deepseek ? 1 : 0, xixiapi ? 1 : 0, animations ? 1 : 0, static_cast<unsigned>(language), static_cast<int>(tzMinutes), static_cast<unsigned long>(pollSeconds));
  finishLine(line, n);
}

void HistoryLog::logWifi(bool configured, bool connected) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "wifi"));
  n += snprintf(line + n, sizeof(line) - n, ",\"configured\":%d,\"connected\":%d", configured ? 1 : 0, connected ? 1 : 0);
  finishLine(line, n);
}

void HistoryLog::logTimeSync(int64_t epoch, bool rtcWriteOk) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "time_sync"));
  n += snprintf(line + n, sizeof(line) - n, ",\"epoch\":%lld,\"rtc_write\":%d", static_cast<long long>(epoch), rtcWriteOk ? 1 : 0);
  finishLine(line, n);
}

void HistoryLog::logBalance(int slot, uint8_t kind, uint16_t profileId, const char* alias,
                            ProviderState state, bool usable, const char* amount,
                            const char* currency, uint32_t fetchedAt) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "balance"));
  char safeAlias[40]; safeLabelText(safeAlias, sizeof(safeAlias), alias);
  n += snprintf(line + n, sizeof(line) - n, ",\"src\":\"%s\",\"slot\":%d,\"profile\":%u,\"alias\":\"%s\",\"state\":\"%s\"",
                kind == 0 ? "deepseek" : "xixiapi", slot, static_cast<unsigned>(profileId), safeAlias, stateName(state));
  if(state == ProviderState::Fresh) {
    char a[24], c[16]; safeToken(a, sizeof(a), amount); safeToken(c, sizeof(c), currency);
    n += snprintf(line + n, sizeof(line) - n, ",\"usable\":%d,\"amount\":\"%s\",\"cur\":\"%s\",\"fetched_at\":%lu", usable ? 1 : 0, a, c, static_cast<unsigned long>(fetchedAt));
  }
  finishLine(line, n);
}

void HistoryLog::logSettings(bool animations, uint8_t language, int16_t tzMinutes, uint32_t pollSeconds, bool saved) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "settings"));
  n += snprintf(line + n, sizeof(line) - n, ",\"anim\":%d,\"lang\":%u,\"tz_min\":%d,\"poll_s\":%lu,\"saved\":%d", animations ? 1 : 0, static_cast<unsigned>(language), static_cast<int>(tzMinutes), static_cast<unsigned long>(pollSeconds), saved ? 1 : 0);
  finishLine(line, n);
}

void HistoryLog::logCredentialsCleared(bool ok) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "credentials_cleared"));
  n += snprintf(line + n, sizeof(line) - n, ",\"ok\":%d", ok ? 1 : 0);
  finishLine(line, n);
}

void HistoryLog::logAdmin(const char* action, bool ok) {
  char a[32]; safeToken(a, sizeof(a), action);
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "admin"));
  n += snprintf(line + n, sizeof(line) - n, ",\"action\":\"%s\",\"ok\":%d", a, ok ? 1 : 0);
  finishLine(line, n);
}

void HistoryLog::logKey(KeyEvent ev) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "key"));
  n += snprintf(line + n, sizeof(line) - n, ",\"name\":\"%s\"", keyName(ev));
  finishLine(line, n);
}

void HistoryLog::logEnvironment(bool ok, uint32_t epoch, float tempC, float humidity) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "env"));
  if(!ok) {
    n += snprintf(line + n, sizeof(line) - n, ",\"ok\":0");
    finishLine(line, n); return;
  }
  const int ti = static_cast<int>(lroundf(tempC * 10.0f));
  const int hi = static_cast<int>(lroundf(humidity * 10.0f));
  const int at = ti < 0 ? -ti : ti;
  n += snprintf(line + n, sizeof(line) - n, ",\"epoch\":%lu,\"temp_c\":%s%d.%d,\"rh\":%d.%d,\"ok\":1",
                static_cast<unsigned long>(epoch), ti < 0 ? "-" : "", at / 10, at % 10, hi / 10, hi % 10);
  finishLine(line, n);
}

void HistoryLog::logAlert(uint16_t profileId, const char* action, uint8_t mask, uint32_t epoch, int detail) {
  char line[kLineSize]; int n = static_cast<int>(prefix(line, sizeof(line), "alert"));
  char act[16]; safeToken(act, sizeof(act), action ? action : "unknown");
  char reasons[80]; reasons[0] = '\0'; size_t used = 0;
  for(uint8_t r = 0; r < guardlogic::ReasonCount; ++r) {
    if(!(mask & guardlogic::bitFor(r))) continue;
    const int m = snprintf(reasons + used, sizeof(reasons) - used, "%s%s", used ? "+" : "", guardlogic::reasonName(r));
    if(m < 0) break; const size_t add = static_cast<size_t>(m); if(used + add >= sizeof(reasons)) break; used += add;
  }
  n += snprintf(line + n, sizeof(line) - n, ",\"profile\":%u,\"action\":\"%s\",\"mask\":%u,\"reasons\":\"%s\",\"epoch\":%lu,\"detail\":%d",
                static_cast<unsigned>(profileId), act, static_cast<unsigned>(mask), reasons, static_cast<unsigned long>(epoch), detail);
  finishLine(line, n);
}

HistoryLog::Stats HistoryLog::stats() const {
  Stats s;
  s.mounted = mounted_.load();
  s.currentBytes = currentBytes_.load();
  s.oldBytes = oldBytes_.load();
  s.rotations = rotations_.load();
  s.dropped = dropped_.load();
  s.queued = queue_ ? uxQueueMessagesWaiting(queue_) : 0;
  s.qaRemaining = qaRemaining_.load();
  return s;
}

namespace {
constexpr size_t kEnvTailBytes = 256 * 1024;
bool envJsonNumber(const char* line, const char* key, double& out) {
  const char* p = strstr(line, key);
  if(!p) return false;
  p += strlen(key);
  char* end = nullptr; const double value = strtod(p, &end);
  if(end == p) return false;
  out = value; return true;
}
void parseEnvTail(const char* path, EnvHistoryModel& out) {
  struct stat st{};
  if(stat(path, &st) != 0 || st.st_size <= 0) return;
  const size_t len = static_cast<size_t>(st.st_size);
  const size_t want = len > kEnvTailBytes ? kEnvTailBytes : len;
  char* buf = static_cast<char*>(heap_caps_malloc(want + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if(!buf) buf = static_cast<char*>(malloc(want + 1));
  if(!buf) return;
  FILE* f = fopen(path, "rb");
  if(!f) { free(buf); return; }
  fseek(f, -static_cast<long>(want), SEEK_END);
  const size_t got = fread(buf, 1, want, f); fclose(f);
  buf[got] = '\0';
  char* p = buf; char* end = buf + got;
  if(want < len) { char* nl = static_cast<char*>(memchr(p, '\n', end - p)); if(!nl) { free(buf); return; } p = nl + 1; }
  while(p < end) {
    char* nl = static_cast<char*>(memchr(p, '\n', end - p));
    char* lineEnd = nl ? nl : end;
    *lineEnd = '\0';
    if(strstr(p, "\"ev\":\"env\"") && strstr(p, "\"ok\":1")) {
      double ep = 0, t = 0, h = 0;
      if(envJsonNumber(p, "\"epoch\":", ep) && envJsonNumber(p, "\"temp_c\":", t) && envJsonNumber(p, "\"rh\":", h)) {
        const uint32_t epoch = ep >= 1767225600.0 && ep < 4294967295.0 ? static_cast<uint32_t>(ep) : 0;
        if(epoch != 0 && t >= -40.0 && t <= 125.0 && h >= 0.0 && h <= 100.0) {
          EnvSample s; s.epoch = epoch; s.tempDeci = static_cast<int16_t>(lround(t * 10.0)); s.rhDeci = static_cast<uint16_t>(lround(h * 10.0)); out.push(s);
        }
      }
    }
    if(!nl) break; p = nl + 1;
  }
  free(buf);
}
constexpr size_t kGuardTailBytes = 768 * 1024;
bool jsonUintField(const char* line, const char* key, uint32_t& out) {
  const char* p = strstr(line, key); if(!p) return false; p += strlen(key);
  if(*p < '0' || *p > '9') return false; char* end = nullptr; const unsigned long v = strtoul(p, &end, 10);
  if(end == p || v > 0xffffffffUL) return false; out = static_cast<uint32_t>(v); return true;
}
bool jsonQuotedField(const char* line, const char* key, char* out, size_t cap) {
  if(!out || cap == 0) return false; out[0] = '\0';
  const char* p = strstr(line, key); if(!p) return false; p += strlen(key);
  size_t n = 0; while(*p && *p != '"' && n + 1 < cap) { const unsigned char ch = static_cast<unsigned char>(*p); if(ch < 0x20 || ch == '\\') return false; out[n++] = *p++; }
  if(*p != '"') return false; out[n] = '\0'; return n > 0;
}
size_t parseGuardTail(const char* path, guardlogic::BalanceGuard& guard, uint32_t nowEpoch) {
  struct stat st{}; if(stat(path, &st) != 0 || st.st_size <= 0) return 0;
  const size_t len = static_cast<size_t>(st.st_size); const size_t want = len > kGuardTailBytes ? kGuardTailBytes : len;
  char* buf = static_cast<char*>(heap_caps_malloc(want + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if(!buf) buf = static_cast<char*>(malloc(want + 1)); if(!buf) return 0;
  FILE* f = fopen(path, "rb"); if(!f) { free(buf); return 0; }
  fseek(f, -static_cast<long>(want), SEEK_END); const size_t got = fread(buf, 1, want, f); fclose(f); buf[got] = '\0';
  size_t accepted = 0; char* p = buf; char* end = buf + got;
  if(want < len) { char* nl = static_cast<char*>(memchr(p, '\n', end - p)); if(!nl) { free(buf); return 0; } p = nl + 1; }
  while(p < end) {
    char* nl = static_cast<char*>(memchr(p, '\n', end - p)); char* lineEnd = nl ? nl : end; const char saved = *lineEnd; *lineEnd = '\0';
    if(strstr(p, "\"ev\":\"balance\"") && strstr(p, "\"state\":\"fresh\"") && strstr(p, "\"usable\":1")) {
      uint32_t profile = 0, epoch = 0; char amount[28]{}; char currency[12]{}; int64_t micros = 0;
      if(jsonUintField(p, "\"profile\":", profile) && jsonUintField(p, "\"fetched_at\":", epoch) &&
         jsonQuotedField(p, "\"amount\":\"", amount, sizeof(amount)) && jsonQuotedField(p, "\"cur\":\"", currency, sizeof(currency)) &&
         moneyutil::parse(amount, micros) && micros >= 0 && profile >= 1 && profile <= guardlogic::kMaxProfiles &&
         epoch >= kMinEpoch && epoch <= nowEpoch + 300u && static_cast<uint64_t>(nowEpoch) - epoch <= guardlogic::kTrendWindowSec) {
        if(guard.restoreSample(static_cast<uint16_t>(profile), epoch, micros, currency)) ++accepted;
      }
    }
    *lineEnd = saved; if(!nl) break; p = nl + 1;
  }
  free(buf); return accepted;
}
} // namespace

bool HistoryLog::loadEnvHistory(EnvHistoryModel& out) {
  out.clear();
  if(!mounted_.load() || !fsLock_) return false;
  if(xSemaphoreTake(fsLock_, pdMS_TO_TICKS(500)) != pdTRUE) return false;
  if(file_) { fflush(file_); fclose(file_); file_ = nullptr; }
  parseEnvTail(kOld, out);
  parseEnvTail(kCurrent, out);
  xSemaphoreGive(fsLock_);
  return true;
}

size_t HistoryLog::loadGuardSamples(guardlogic::BalanceGuard& guard, uint32_t nowEpoch) {
  if(!mounted_.load() || !fsLock_ || nowEpoch < kMinEpoch) return 0;
  if(xSemaphoreTake(fsLock_, pdMS_TO_TICKS(700)) != pdTRUE) return 0;
  if(file_) { fflush(file_); fclose(file_); file_ = nullptr; }
  const size_t n = parseGuardTail(kOld, guard, nowEpoch) + parseGuardTail(kCurrent, guard, nowEpoch);
  xSemaphoreGive(fsLock_);
  return n;
}

const char* HistoryLog::readSegment(bool oldSegment, size_t maxBytes, size_t& outLen) {
  outLen = 0;
  if(!mounted_.load() || !fsLock_) return nullptr;
  if(maxBytes > sizeof(inspectBuf_) - 1) maxBytes = sizeof(inspectBuf_) - 1;
  if(xSemaphoreTake(fsLock_, pdMS_TO_TICKS(100)) != pdTRUE) return nullptr;
  // FatFs may not allow a second reader on the currently open append handle.
  // Flush/close it under the lock; the worker reopens append lazily on its next write.
  if(file_) { fflush(file_); fclose(file_); file_ = nullptr; }
  FILE* f = fopen(oldSegment ? kOld : kCurrent, "rb");
  if(f) {
    fseek(f, 0, SEEK_END); const long len = ftell(f);
    if(len > 0) {
      size_t start = static_cast<size_t>(len) > maxBytes ? static_cast<size_t>(len) - maxBytes : 0;
      fseek(f, static_cast<long>(start), SEEK_SET);
      outLen = fread(inspectBuf_, 1, maxBytes, f);
      inspectBuf_[outLen] = '\0';
    }
    fclose(f);
  }
  xSemaphoreGive(fsLock_);
  return inspectBuf_;
}
