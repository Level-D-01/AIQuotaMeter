#pragma once

#include <Arduino.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "sdmmc_cmd.h"
#include "app_state.h"
#include "balance_guard.h"

// Append-only event history on the TF card. Mounting, I/O, rotation and flush run
// on a dedicated low-priority worker; callers only format a small JSON line and
// enqueue it without waiting. All lines are self-contained JSON objects.
// At most two 5 MiB segments exist under /sdcard/ai-dash (10 MiB total).
class HistoryLog {
 public:
  struct Stats {
    bool mounted = false;
    uint32_t currentBytes = 0;
    uint32_t oldBytes = 0;
    uint32_t rotations = 0;
    uint32_t dropped = 0;
    uint32_t queued = 0;
    uint32_t qaRemaining = 0;
  };

  bool begin();
  // Short, bounded critical sections for the photo/file browser. sdLock flushes and
  // closes the append handle; the logging worker reopens it lazily on its next write.
  bool sdLock(uint32_t timeoutMs = 500);
  void sdUnlock();
  bool sdMounted() const { return mounted_.load(); }
  void setTimezone(int16_t tzMinutes) { tzMinutes_.store(tzMinutes); }

  void logBoot(int resetReason, uint32_t freeHeap, bool wifi, bool deepseek, bool xixiapi,
               bool animations, uint8_t language, int16_t tzMinutes, uint32_t pollSeconds);
  void logWifi(bool configured, bool connected);
  void logTimeSync(int64_t epoch, bool rtcWriteOk);
  void logBalance(int slot, uint8_t kind, uint16_t profileId, const char* alias,
                  ProviderState state, bool usable, const char* amount,
                  const char* currency, uint32_t fetchedAt);
  void logSettings(bool animations, uint8_t language, int16_t tzMinutes, uint32_t pollSeconds, bool saved);
  void logCredentialsCleared(bool ok);
  void logAdmin(const char* action, bool ok);
  void logKey(KeyEvent ev);
  // ok=false records only a failed sensor read. Environment lines carry temp_c/rh
  // (one decimal) and an epoch for the chart; they contain no credentials.
  void logEnvironment(bool ok, uint32_t epoch, float tempC, float humidity);
  // Balance Guard state transitions/sound attempts. mask is the alert reason bitmask; no secrets.
  void logAlert(uint16_t profileId, const char* action, uint8_t mask, uint32_t epoch, int detail);

  // QA/support controls; all are non-blocking requests handled by the worker.
  void requestFlush() { flushRequested_.store(true); }
  void requestClear() { clearRequested_.store(true); }
  void requestQa(uint32_t lines) { qaRemaining_.fetch_add(lines); }
  Stats stats() const;
  // Copies up to maxBytes (bounded to 2048) from the current or previous segment.
  // Returns bytes copied into the internal inspection buffer; the buffer stays valid
  // until the next readSegment call. Console use only.
  const char* readSegment(bool oldSegment, size_t maxBytes, size_t& outLen);
  // Blocking inspection helper for manual chart opening: closes the append handle,
  // reads up to 256 KiB tail from old then current segment under fsLock, and keeps
  // the newest <=1,440 valid env samples in chronological order.
  bool loadEnvHistory(EnvHistoryModel& out);
  // Reads bounded tails of old/current balance Fresh events and restores recent
  // numeric samples into Balance Guard. Returns number of accepted samples.
  size_t loadGuardSamples(guardlogic::BalanceGuard& guard, uint32_t nowEpoch);

 private:
  static constexpr size_t kLineSize = 256;
  struct Record { char line[kLineSize]; };
  static void taskEntry(void* arg);
  void taskLoop();
  bool mountLocked();
  void unmountLocked(bool ioError);
  bool ensureOpenLocked();
  bool rotateLocked();
  bool writeLineLocked(const char* line, size_t len);
  bool flushLocked();
  void clearFilesLocked();
  void dropQueuedLocked();
  void processQa();
  size_t prefix(char* out, size_t cap, const char* event) const;
  void submitLine(const char* line);
  void finishLine(char* line, int n);

  QueueHandle_t queue_ = nullptr;
  SemaphoreHandle_t fsLock_ = nullptr;
  TaskHandle_t task_ = nullptr;
  FILE* file_ = nullptr; // worker-owned
  sdmmc_card_t* card_ = nullptr; // low-level mounted handle, worker-owned
  bool unmountPendingIo_ = false;
  std::atomic<bool> mounted_{false};
  std::atomic<bool> flushRequested_{false};
  std::atomic<bool> clearRequested_{false};
  std::atomic<uint32_t> qaRemaining_{0};
  std::atomic<uint32_t> rotations_{0};
  std::atomic<uint32_t> dropped_{0};
  std::atomic<uint32_t> currentBytes_{0};
  std::atomic<uint32_t> oldBytes_{0};
  std::atomic<int16_t> tzMinutes_{480};
  uint32_t qaSeq_ = 1; // worker-owned
  char inspectBuf_[2050]{};
};
