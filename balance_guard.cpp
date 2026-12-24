#include "balance_guard.h"
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>

namespace guardlogic {
namespace {
constexpr uint16_t kSampleCoalesceSec = 60;
bool currencyEq(const char* a, const char* b) { return a && b && strcmp(a, b) == 0; }
}

const char* reasonName(uint8_t r) {
  switch(r) {
    case LowBalance: return "low_balance";
    case LowRunway: return "low_runway";
    case Auth: return "auth";
    case Unavailable: return "unavailable";
    case Stale: return "stale";
    default: return "unknown";
  }
}

uint8_t reasonPriority(uint8_t r) {
  switch(r) {
    case Auth: return 0;
    case Unavailable: return 1;
    case LowBalance: return 2;
    case LowRunway: return 3;
    case Stale: return 4;
    default: return 255;
  }
}

bool validRepeat(uint16_t m) { return m == 0 || m == 30 || m == 60 || m == 180; }
bool validSettings(const Settings& s) {
  return s.volume <= 100 && s.quietStartMin < 1440 && s.quietEndMin < 1440 && validRepeat(s.repeatMinutes);
}
bool validRule(const Rule& r) {
  if(r.runwayDays > 99) return false;
  if(r.lowEnabled) {
    if(r.lowMicros <= 0 || r.lowMicros > kMaxThresholdMicros) return false;
    const size_t n = strnlen(r.currency, sizeof(r.currency));
    if(n == 0 || n >= sizeof(r.currency)) return false;
    for(size_t i = 0; i < n; ++i) { const unsigned char c = static_cast<unsigned char>(r.currency[i]); if(c < 0x21 || c > 0x7e) return false; }
  }
  return true;
}

bool isQuiet(const Settings& s, int localMinute, bool timeValid) {
  if(!timeValid || !s.quietEnabled) return false;
  if(s.quietStartMin == s.quietEndMin) return false;
  const int m = ((localMinute % 1440) + 1440) % 1440;
  const int a = s.quietStartMin, b = s.quietEndMin;
  if(a < b) return m >= a && m < b;
  return m >= a || m < b;
}

void TrendSeries::clear() {
  count = 0; dropped = 0; memset(samples, 0, sizeof(samples));
}

bool TrendSeries::addSample(uint32_t epoch, int64_t micros) {
  if(epoch == 0 || micros < 0) return false;
  if(count > 0) {
    const Sample& last = samples[count - 1];
    if(epoch < last.epoch) return false;
    if(epoch == last.epoch) return false;
    if(epoch - last.epoch < kSampleCoalesceSec) { samples[count - 1].epoch = epoch; samples[count - 1].micros = micros; return true; }
  }
  if(count >= kTrendMaxSamples) {
    memmove(&samples[0], &samples[1], (kTrendMaxSamples - 1) * sizeof(Sample));
    count = kTrendMaxSamples - 1;
    if(dropped < 65535) ++dropped;
  }
  samples[count].epoch = epoch; samples[count].micros = micros; ++count;
  return true;
}

TrendResult TrendSeries::compute(uint32_t nowEpoch, bool timeValid, uint32_t pollSeconds) const {
  TrendResult out{};
  if(!timeValid || nowEpoch == 0) { out.reason = TimeInvalid; return out; }
  size_t start = count;
  for(size_t i = 0; i < count; ++i) {
    if(samples[i].epoch > nowEpoch) break;
    if(static_cast<uint64_t>(nowEpoch) - samples[i].epoch <= kTrendWindowSec) { start = i; break; }
  }
  if(start >= count) { out.reason = NeedMoreSamples; return out; }
  const size_t n = count - start;
  out.sampleCount = static_cast<uint16_t>(n);
  if(n < 3) { out.reason = NeedMoreSamples; return out; }
  const uint32_t oldest = samples[start].epoch, newest = samples[count - 1].epoch;
  out.spanSeconds = newest - oldest;
  const uint32_t maxGap = (pollSeconds > 43200u ? 86400u : static_cast<uint32_t>(pollSeconds) * 2u) > 1800u ? (pollSeconds > 43200u ? 86400u : static_cast<uint32_t>(pollSeconds) * 2u) : 1800u;
  uint32_t covered = 0;
  long double spent = 0.0L;
  Sample prev = samples[start];
  for(size_t i = start + 1; i < count; ++i) {
    const Sample& cur = samples[i];
    const uint32_t dt = cur.epoch - prev.epoch;
    if(dt == 0) { prev = cur; continue; }
    if(dt <= maxGap) {
      covered += dt;
      if(cur.micros < prev.micros) spent += static_cast<long double>(prev.micros - cur.micros);
    }
    prev = cur;
  }
  out.coveredSeconds = covered;
  if(covered < kTrendMinCoveredSec) { out.reason = NeedMoreTime; return out; }
  if(static_cast<uint64_t>(covered) * 2u < out.spanSeconds) { out.reason = LowCoverage; return out; }
  out.valid = true; out.reason = TrendOk;
  if(spent <= 0.0L) { out.dailyBurnMicros = 0; out.infinite = true; out.daysLeft = 0.0; out.daysLeftMilli = 0; return out; }
  const long double burn = spent * 86400.0L / static_cast<long double>(covered);
  const long double rounded = floorl(burn + 0.5L);
  out.dailyBurnMicros = rounded >= static_cast<long double>(INT64_MAX) ? INT64_MAX : static_cast<int64_t>(rounded);
  if(out.dailyBurnMicros <= 0) { out.dailyBurnMicros = 0; out.infinite = true; return out; }
  const long double latest = static_cast<long double>(samples[count - 1].micros);
  const long double days = latest / static_cast<long double>(out.dailyBurnMicros);
  out.daysLeft = days > 1.0e9L ? 1.0e9 : static_cast<double>(days);
  const long double milli = days * 1000.0L;
  out.daysLeftMilli = milli >= static_cast<long double>(UINT32_MAX) ? UINT32_MAX : static_cast<uint32_t>(milli < 0 ? 0 : floorl(milli + 0.5L));
  out.infinite = false;
  return out;
}

BalanceGuard::BalanceGuard() { reset(); }

void BalanceGuard::reset() {
  settings_ = Settings{};
  memset(profiles_, 0, sizeof(profiles_)); profileCount_ = 0;
  memset(trends_, 0, sizeof(trends_));
  eventHead_ = eventCount_ = 0;
  ++revision_;
}

bool BalanceGuard::setSettings(const Settings& s) {
  if(!validSettings(s)) return false;
  if(memcmp(&settings_, &s, sizeof(Settings)) == 0) return true;
  settings_ = s; ++revision_; return true;
}

uint32_t BalanceGuard::staleAfterSeconds(uint32_t pollSeconds) const {
  const uint64_t three = static_cast<uint64_t>(pollSeconds) * 3u;
  return static_cast<uint32_t>(three > 900u ? three : 900u);
}

Profile* BalanceGuard::findProfile(uint16_t id) {
  for(size_t i = 0; i < profileCount_; ++i) if(profiles_[i].id == id) return &profiles_[i];
  return nullptr;
}
const Profile* BalanceGuard::findProfile(uint16_t id) const {
  for(size_t i = 0; i < profileCount_; ++i) if(profiles_[i].id == id) return &profiles_[i];
  return nullptr;
}
Profile* BalanceGuard::ensureProfile(uint16_t id) {
  if(id == 0) return nullptr;
  if(Profile* p = findProfile(id)) return p;
  if(profileCount_ >= kMaxProfiles) return nullptr;
  Profile* p = &profiles_[profileCount_++];
  memset(p, 0, sizeof(*p)); p->id = id;
  return p;
}

void BalanceGuard::pushEvent(uint16_t profileId, uint8_t kind, uint8_t mask) {
  if(mask == 0) return;
  if(eventCount_ >= kEventQueue) { eventHead_ = (eventHead_ + 1) % kEventQueue; --eventCount_; }
  const size_t idx = (eventHead_ + eventCount_) % kEventQueue;
  events_[idx] = Event{profileId, kind, mask}; ++eventCount_;
}
bool BalanceGuard::popEvent(Event& out) {
  if(eventCount_ == 0) return false;
  out = events_[eventHead_]; eventHead_ = (eventHead_ + 1) % kEventQueue; --eventCount_;
  return true;
}

uint8_t BalanceGuard::clearConditions(Profile& p, uint8_t mask, uint32_t epoch) {
  (void)epoch;
  const uint8_t removed = static_cast<uint8_t>(p.activeMask & mask);
  if(removed == 0) return 0;
  p.activeMask = static_cast<uint8_t>(p.activeMask & ~mask);
  p.ackedMask = static_cast<uint8_t>(p.ackedMask & ~removed);
  p.soundedMask = static_cast<uint8_t>(p.soundedMask & ~removed);
  for(uint8_t r = 0; r < ReasonCount; ++r) if(removed & bitFor(r)) { p.lastSoundEpoch[r] = 0; p.lastSoundMono[r] = 0; }
  pushEvent(p.id, EvClear, removed);
  return removed;
}

uint8_t BalanceGuard::clearAllConditions(uint16_t id, uint32_t epoch) {
  Profile* p = findProfile(id); if(!p) return 0;
  const uint8_t removed = clearConditions(*p, 0xFF, epoch);
  if(removed) ++revision_;
  return removed;
}

bool BalanceGuard::setCondition(Profile& p, uint8_t reason, bool active, uint32_t epoch) {
  if(reason >= ReasonCount) return false;
  const uint8_t bit = bitFor(reason);
  const bool was = (p.activeMask & bit) != 0;
  if(active && !was) {
    p.activeMask |= bit;
    p.ackedMask = static_cast<uint8_t>(p.ackedMask & ~bit);
    p.soundedMask = static_cast<uint8_t>(p.soundedMask & ~bit);
    p.lastSoundEpoch[reason] = 0; p.lastSoundMono[reason] = 0;
    if(epoch > p.lastAlertEpoch) p.lastAlertEpoch = epoch;
    pushEvent(p.id, EvTrigger, bit); ++revision_; return true;
  }
  if(!active && was) {
    clearConditions(p, bit, epoch); ++revision_; return true;
  }
  return false;
}

bool BalanceGuard::setRule(uint16_t id, const Rule& rule) {
  if(!validRule(rule)) return false;
  Profile* p = ensureProfile(id); if(!p) return false;
  const Rule old = p->rule;
  if(memcmp(&old, &rule, sizeof(Rule)) == 0) return true;
  p->rule = rule;
  if(!rule.enabled) {
    if(clearConditions(*p, 0xFF, 0)) ++revision_;
  } else {
    uint8_t mask = 0;
    if(old.lowEnabled != rule.lowEnabled || old.lowMicros != rule.lowMicros || strcmp(old.currency, rule.currency) != 0) mask |= bitFor(LowBalance);
    if(old.runwayDays != rule.runwayDays) mask |= bitFor(LowRunway);
    if(mask && clearConditions(*p, mask, 0)) ++revision_;
  }
  ++revision_;
  return true;
}

bool BalanceGuard::removeProfile(uint16_t id) {
  for(size_t i = 0; i < profileCount_; ++i) {
    if(profiles_[i].id != id) continue;
    if(profiles_[i].activeMask && clearConditions(profiles_[i], 0xFF, 0)) ++revision_;
    resetTrend(id);
    for(size_t j = i + 1; j < profileCount_; ++j) profiles_[j - 1] = profiles_[j];
    --profileCount_; memset(&profiles_[profileCount_], 0, sizeof(Profile));
    ++revision_; return true;
  }
  return false;
}

void BalanceGuard::setMonitored(uint16_t id, bool bound, uint32_t nowEpoch) {
  Profile* p = findProfile(id); if(!p) return;
  if(bound) {
    if(!p->monitored) { p->monitored = true; p->monitorStartEpoch = nowEpoch; ++revision_; }
  } else if(p->monitored) {
    p->monitored = false; p->monitorStartEpoch = 0;
    if(clearConditions(*p, 0xFF, nowEpoch)) ++revision_;
  }
}

void BalanceGuard::resetSession(uint16_t id, uint32_t nowEpoch) {
  Profile* p = findProfile(id); if(!p) return;
  const bool changed = clearConditions(*p, 0xFF, 0) != 0;
  p->hasFresh = false; p->freshEpoch = 0; p->numericAlertsAllowed = false; p->monitorStartEpoch = nowEpoch;
  resetTrend(id);
  if(changed || true) ++revision_;
}

void BalanceGuard::syncMonitorStart(uint32_t nowEpoch) {
  if(nowEpoch == 0) return;
  for(size_t i = 0; i < profileCount_; ++i) {
    Profile& p = profiles_[i];
    if(p.monitored && !p.hasFresh && p.monitorStartEpoch == 0) p.monitorStartEpoch = nowEpoch;
  }
}

TrendSeries* BalanceGuard::findTrend(uint16_t id) {
  for(size_t i = 0; i < kMaxMonitored; ++i) if(trends_[i].profileId == id) return &trends_[i];
  return nullptr;
}
const TrendSeries* BalanceGuard::findTrend(uint16_t id) const {
  for(size_t i = 0; i < kMaxMonitored; ++i) if(trends_[i].profileId == id) return &trends_[i];
  return nullptr;
}
void BalanceGuard::resetTrend(uint16_t id) {
  for(size_t i = 0; i < kMaxMonitored; ++i) if(trends_[i].profileId == id) memset(&trends_[i], 0, sizeof(TrendSeries));
}

bool BalanceGuard::restoreSample(uint16_t id, uint32_t epoch, int64_t micros, const char* currency) {
  if(!findProfile(id) || epoch == 0 || micros < 0 || !currency || !currency[0]) return false;
  TrendSeries* t = findTrend(id);
  if(!t) {
    for(size_t i = 0; i < kMaxMonitored; ++i) if(trends_[i].profileId == 0) { t = &trends_[i]; break; }
    if(!t) return false;
    memset(t, 0, sizeof(*t)); t->profileId = id;
  }
  if(!currencyEq(t->currency, currency)) { t->clear(); memset(t->currency, 0, sizeof(t->currency)); }
  if(t->currency[0] == '\0') { snprintf(t->currency, sizeof(t->currency), "%s", currency); }
  return t->addSample(epoch, micros);
}

TrendResult BalanceGuard::trend(uint16_t id, uint32_t nowEpoch, bool timeValid, uint32_t pollSeconds) const {
  const TrendSeries* t = findTrend(id);
  if(!t || t->count == 0) { TrendResult out{}; out.reason = timeValid ? NeedMoreSamples : TimeInvalid; return out; }
  return t->compute(nowEpoch, timeValid, pollSeconds);
}

void BalanceGuard::onFresh(uint16_t id, uint32_t epoch, bool timeValid, int64_t micros, bool numeric, bool usable, const char* currency, uint32_t pollSeconds) {
  Profile* p = ensureProfile(id); if(!p) return;
  if(!currency) currency = "";
  bool dirty = clearConditions(*p, bitFor(Stale) | bitFor(Auth), epoch) != 0;
  p->hasFresh = true;
  p->freshEpoch = (timeValid && epoch > 0) ? epoch : 0;
  if(p->freshEpoch == 0 && timeValid && epoch == 0) p->freshEpoch = 0;
  const bool allowed = usable && numeric && micros >= 0;
  p->numericAlertsAllowed = allowed;
  if(!allowed) {
    resetTrend(id);
  } else if(timeValid && epoch > 0) {
    TrendSeries* t = findTrend(id);
    if(!t) { for(size_t i = 0; i < kMaxMonitored; ++i) if(trends_[i].profileId == 0) { t = &trends_[i]; memset(t, 0, sizeof(*t)); t->profileId = id; break; } }
    if(t) {
      if(t->currency[0] && !currencyEq(t->currency, currency)) { t->clear(); memset(t->currency, 0, sizeof(t->currency)); }
      if(!t->currency[0]) snprintf(t->currency, sizeof(t->currency), "%s", currency);
      t->addSample(epoch, micros);
    }
  }
  if(!p->rule.enabled || !p->monitored) {
    if(clearConditions(*p, 0xFF, epoch)) dirty = true;
    if(dirty) ++revision_;
    return;
  }
  if(!usable) {
    bool d = clearConditions(*p, bitFor(LowBalance) | bitFor(LowRunway) | bitFor(Unavailable), epoch) != 0;
    if(setCondition(*p, Unavailable, true, epoch)) d = false; // setCondition maintains revision
    if(d) ++revision_;
    return;
  }
  if(clearConditions(*p, bitFor(Unavailable), epoch)) dirty = true;
  if(!numeric) {
    if(clearConditions(*p, bitFor(LowBalance) | bitFor(LowRunway), epoch)) dirty = true;
    if(dirty) ++revision_;
    return;
  }
  bool lowActive = false;
  if(p->rule.lowEnabled && p->rule.lowMicros > 0 && currencyEq(p->rule.currency, currency)) {
    const bool was = (p->activeMask & bitFor(LowBalance)) != 0;
    if(was) lowActive = !(static_cast<long double>(micros) >= static_cast<long double>(p->rule.lowMicros) * 1.05L);
    else lowActive = micros < p->rule.lowMicros;
  }
  setCondition(*p, LowBalance, lowActive, epoch);
  if(dirty) ++revision_;
  if(timeValid && epoch > 0) evaluateRunway(*p, epoch, true, pollSeconds);
}

void BalanceGuard::onAuthError(uint16_t id, uint32_t epoch) {
  Profile* p = findProfile(id); if(!p) return;
  p->numericAlertsAllowed = false;
  bool removed = clearConditions(*p, bitFor(LowBalance) | bitFor(LowRunway) | bitFor(Unavailable) | bitFor(Stale), 0) != 0;
  if(p->rule.enabled && p->monitored) {
    if(removed) ++revision_;
    setCondition(*p, Auth, true, epoch);
  } else {
    if(clearConditions(*p, bitFor(Auth), 0)) removed = true;
    if(removed) ++revision_;
  }
}

void BalanceGuard::evaluateRunway(Profile& p, uint32_t nowEpoch, bool timeValid, uint32_t pollSeconds) {
  if(!timeValid) return;
  bool active = false;
  if(p.rule.enabled && p.monitored && p.numericAlertsAllowed && p.rule.runwayDays > 0) {
    const TrendResult tr = trend(p.id, nowEpoch, true, pollSeconds);
    if(tr.valid && tr.dailyBurnMicros > 0 && !tr.infinite) {
      const bool was = (p.activeMask & bitFor(LowRunway)) != 0;
      if(was) active = !(tr.daysLeft >= static_cast<double>(p.rule.runwayDays) * 1.2);
      else active = tr.daysLeft < static_cast<double>(p.rule.runwayDays);
    }
  }
  setCondition(p, LowRunway, active, nowEpoch);
}

void BalanceGuard::tick(uint32_t nowEpoch, uint32_t nowMono, bool timeValid, uint32_t pollSeconds) {
  (void)nowMono;
  for(size_t i = 0; i < profileCount_; ++i) {
    Profile& p = profiles_[i];
    if(!p.rule.enabled || !p.monitored) {
      if(p.activeMask && clearConditions(p, 0xFF, nowEpoch)) ++revision_;
      continue;
    }
    if(!timeValid || nowEpoch == 0) {
      if(clearConditions(p, bitFor(Stale), nowEpoch)) ++revision_;
      continue;
    }
    if(!p.hasFresh && p.monitorStartEpoch == 0) p.monitorStartEpoch = nowEpoch;
    const uint32_t ref = (p.hasFresh && p.freshEpoch > 0) ? p.freshEpoch : p.monitorStartEpoch;
    const int64_t age = ref > 0 ? static_cast<int64_t>(nowEpoch) - static_cast<int64_t>(ref) : -1;
    const bool shouldStale = ref > 0 && age > static_cast<int64_t>(staleAfterSeconds(pollSeconds)) && !(p.activeMask & (bitFor(Auth) | bitFor(Unavailable)));
    setCondition(p, Stale, shouldStale, nowEpoch);
    if(p.numericAlertsAllowed) evaluateRunway(p, nowEpoch, true, pollSeconds);
  }
}

bool BalanceGuard::anySoundCondition(const Profile& p, uint8_t reason, bool timeValid, uint32_t nowEpoch, uint32_t nowMono, bool& reminder) const {
  const uint8_t bit = bitFor(reason);
  if(!(p.activeMask & bit) || (p.ackedMask & bit)) return false;
  if(!(p.soundedMask & bit)) { reminder = false; return true; }
  if(settings_.repeatMinutes == 0) return false;
  const uint32_t repeatMs = static_cast<uint32_t>(settings_.repeatMinutes) * 60u * 1000u;
  if(timeValid && nowEpoch > 0 && p.lastSoundEpoch[reason] > 0) {
    const uint32_t repeatSec = static_cast<uint32_t>(settings_.repeatMinutes) * 60u;
    if(nowEpoch >= p.lastSoundEpoch[reason] && nowEpoch - p.lastSoundEpoch[reason] >= repeatSec) { reminder = true; return true; }
    return false;
  }
  if(static_cast<uint32_t>(nowMono - p.lastSoundMono[reason]) >= repeatMs) { reminder = true; return true; }
  return false;
}

SoundDue BalanceGuard::soundDue(bool timeValid, uint32_t nowEpoch, uint32_t nowMono) const {
  SoundDue out{};
  uint8_t bestPri = 255;
  for(size_t i = 0; i < profileCount_; ++i) {
    const Profile& p = profiles_[i];
    if(!p.rule.enabled || !p.monitored) continue;
    for(uint8_t r = 0; r < ReasonCount; ++r) {
      bool reminder = false;
      if(!anySoundCondition(p, r, timeValid, nowEpoch, nowMono, reminder)) continue;
      const uint8_t pri = reasonPriority(r);
      if(!out.due || pri < bestPri) {
        out.due = true; out.profileId = p.id; out.reason = r; out.bit = bitFor(r); out.reminder = reminder; bestPri = pri;
      }
    }
  }
  return out;
}

void BalanceGuard::markDueSounded(bool timeValid, uint32_t nowEpoch, uint32_t nowMono) {
  bool any = false;
  for(size_t i = 0; i < profileCount_; ++i) {
    Profile& p = profiles_[i];
    if(!p.rule.enabled || !p.monitored) continue;
    for(uint8_t r = 0; r < ReasonCount; ++r) {
      bool reminder = false;
      if(!anySoundCondition(p, r, timeValid, nowEpoch, nowMono, reminder)) continue;
      const uint8_t bit = bitFor(r);
      p.soundedMask |= bit;
      p.lastSoundEpoch[r] = (timeValid && nowEpoch > 0) ? nowEpoch : 0;
      p.lastSoundMono[r] = nowMono;
      if(timeValid && nowEpoch > p.lastAlertEpoch) p.lastAlertEpoch = nowEpoch;
      any = true;
    }
  }
  if(any) ++revision_;
}

uint16_t BalanceGuard::ackAll(bool timeValid, uint32_t nowEpoch) {
  (void)timeValid; (void)nowEpoch;
  uint16_t bits = 0; bool any = false;
  for(size_t i = 0; i < profileCount_; ++i) {
    Profile& p = profiles_[i];
    const uint8_t newly = static_cast<uint8_t>(p.activeMask & ~p.ackedMask);
    if(!newly) continue;
    p.ackedMask |= newly;
    for(uint8_t r = 0; r < ReasonCount; ++r) if(newly & bitFor(r)) ++bits;
    pushEvent(p.id, EvAck, newly); any = true;
  }
  if(any) ++revision_;
  return bits;
}

} // namespace guardlogic
