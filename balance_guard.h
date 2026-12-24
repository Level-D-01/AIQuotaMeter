#pragma once

#include <stddef.h>
#include <stdint.h>

// Pure balance-guard logic: money thresholds, trend estimation and alert
// latches. It has no Arduino/NVS/UI/audio dependencies and is safe to test on
// the host as well as on the device.
namespace guardlogic {

constexpr size_t kMaxProfiles = 16;
constexpr size_t kMaxMonitored = 2;
constexpr size_t kTrendMaxSamples = 512;
constexpr size_t kTrendWindowSec = 24u * 3600u;
constexpr uint32_t kTrendMinCoveredSec = 6u * 3600u;
constexpr int64_t kMaxThresholdMicros = 1000000000000000LL; // 1e9 units * 1e6

enum Reason : uint8_t {
  LowBalance = 0,
  LowRunway = 1,
  Auth = 2,
  Unavailable = 3,
  Stale = 4,
  ReasonCount = 5
};
constexpr uint8_t bitFor(uint8_t reason) { return static_cast<uint8_t>(1u << reason); }
const char* reasonName(uint8_t reason);
uint8_t reasonPriority(uint8_t reason); // lower number = higher urgency

struct Settings {
  bool autoSound = false;
  uint8_t volume = 50;
  bool quietEnabled = true;
  uint16_t quietStartMin = 22u * 60u;
  uint16_t quietEndMin = 8u * 60u;
  uint16_t repeatMinutes = 60;
};

struct Rule {
  bool enabled = false;
  bool lowEnabled = false;
  int64_t lowMicros = 0;
  char currency[8]{};
  uint8_t runwayDays = 0; // 0 = off, 1..99
};

bool validRepeat(uint16_t minutes);
bool validSettings(const Settings& s);
bool validRule(const Rule& r);
bool isQuiet(const Settings& s, int localMinute, bool timeValid);

enum TrendInvalidReason : uint8_t {
  TrendOk = 0, NeedMoreSamples = 1, NeedMoreTime = 2, LowCoverage = 3, TimeInvalid = 4
};

struct TrendResult {
  bool valid = false;
  uint8_t reason = NeedMoreSamples;
  int64_t dailyBurnMicros = 0;
  double daysLeft = 0.0;
  uint32_t daysLeftMilli = 0;
  bool infinite = false;
  uint32_t coveredSeconds = 0;
  uint32_t spanSeconds = 0;
  uint16_t sampleCount = 0;
};

struct Sample { uint32_t epoch = 0; int64_t micros = 0; };

struct TrendSeries {
  uint16_t profileId = 0;
  char currency[8]{};
  Sample samples[kTrendMaxSamples]{};
  uint16_t count = 0;
  uint16_t dropped = 0;
  void clear();
  bool addSample(uint32_t epoch, int64_t micros);
  TrendResult compute(uint32_t nowEpoch, bool timeValid, uint32_t pollSeconds) const;
};

struct Profile {
  uint16_t id = 0;
  Rule rule{};
  uint8_t activeMask = 0;
  uint8_t ackedMask = 0;
  uint8_t soundedMask = 0;
  uint32_t lastSoundEpoch[ReasonCount]{};
  uint32_t lastSoundMono[ReasonCount]{};
  uint32_t lastAlertEpoch = 0;
  uint32_t freshEpoch = 0; // most recent successful Fresh (any usable state)
  bool hasFresh = false;
  uint32_t monitorStartEpoch = 0;
  bool monitored = false; // derived from slot binding, not persisted
  bool numericAlertsAllowed = false; // derived from latest live observation
};

enum EventKind : uint8_t { EvTrigger = 1, EvAck = 2, EvClear = 3 };
struct Event { uint16_t profileId = 0; uint8_t kind = 0; uint8_t mask = 0; };

struct SoundDue {
  bool due = false;
  uint16_t profileId = 0;
  uint8_t reason = ReasonCount;
  uint8_t bit = 0;
  bool reminder = false;
};

class BalanceGuard {
 public:
  static constexpr size_t kEventQueue = 64;
  BalanceGuard();
  void reset();

  const Settings& settings() const { return settings_; }
  bool setSettings(const Settings& s);
  uint32_t staleAfterSeconds(uint32_t pollSeconds) const;

  Profile* findProfile(uint16_t id);
  const Profile* findProfile(uint16_t id) const;
  Profile* ensureProfile(uint16_t id);
  size_t profileCount() const { return profileCount_; }
  Profile* profileAt(size_t i) { return i < profileCount_ ? &profiles_[i] : nullptr; }
  const Profile* profileAt(size_t i) const { return i < profileCount_ ? &profiles_[i] : nullptr; }
  bool setRule(uint16_t id, const Rule& rule);
  bool removeProfile(uint16_t id);
  void setMonitored(uint16_t id, bool bound, uint32_t nowEpoch);
  void resetSession(uint16_t id, uint32_t nowEpoch);
  void syncMonitorStart(uint32_t nowEpoch);

  TrendSeries* findTrend(uint16_t id);
  const TrendSeries* findTrend(uint16_t id) const;
  void resetTrend(uint16_t id);
  bool restoreSample(uint16_t id, uint32_t epoch, int64_t micros, const char* currency);
  TrendResult trend(uint16_t id, uint32_t nowEpoch, bool timeValid, uint32_t pollSeconds) const;

  void onFresh(uint16_t id, uint32_t epoch, bool timeValid, int64_t micros,
               bool numeric, bool usable, const char* currency, uint32_t pollSeconds);
  void onAuthError(uint16_t id, uint32_t epoch = 0);
  void tick(uint32_t nowEpoch, uint32_t nowMono, bool timeValid, uint32_t pollSeconds);

  bool popEvent(Event& out);
  uint32_t revision() const { return revision_; }

  SoundDue soundDue(bool timeValid, uint32_t nowEpoch, uint32_t nowMono) const;
  void markDueSounded(bool timeValid, uint32_t nowEpoch, uint32_t nowMono);
  uint16_t ackAll(bool timeValid, uint32_t nowEpoch);
  uint8_t clearAllConditions(uint16_t id, uint32_t epoch);

 private:
  void pushEvent(uint16_t profileId, uint8_t kind, uint8_t mask);
  bool setCondition(Profile& p, uint8_t reason, bool active, uint32_t epoch);
  uint8_t clearConditions(Profile& p, uint8_t mask, uint32_t epoch);
  void evaluateRunway(Profile& p, uint32_t nowEpoch, bool timeValid, uint32_t pollSeconds);
  bool anySoundCondition(const Profile& p, uint8_t reason, bool timeValid, uint32_t nowEpoch, uint32_t nowMono, bool& reminder) const;

  Settings settings_{};
  Profile profiles_[kMaxProfiles]{};
  size_t profileCount_ = 0;
  TrendSeries trends_[kMaxMonitored]{};
  Event events_[kEventQueue]{};
  size_t eventHead_ = 0, eventCount_ = 0;
  uint32_t revision_ = 1;
};

// Deterministic tests for trend math, hysteresis, alert latches, quiet and reminders.
// Returns true when every case passes; on failure err receives a short case name.
bool runSelfTests(char* err, size_t cap);

} // namespace guardlogic
