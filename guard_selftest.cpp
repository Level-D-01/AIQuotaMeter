#include "balance_guard.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace guardlogic {
namespace {
struct TestContext { char* err; size_t cap; int passed; bool fail(const char* name) { snprintf(err, cap, "%s", name); return false; } };
#define CHECK(ctx, cond, name) do { if(!(cond)) return (ctx).fail(name); ++(ctx).passed; } while(0)
constexpr int64_t M = 1000000LL;
constexpr uint32_t T0 = 2000000000u;
bool near(double a, double b, double eps = 0.002) { return std::fabs(a - b) <= eps; }
void add30m(TrendSeries& s, uint32_t start, uint32_t count, int64_t startMicros, int64_t stepMicros) {
  int64_t v = startMicros;
  for(uint32_t i = 0; i < count; ++i) { s.addSample(start + i * 1800u, v); v += stepMicros; }
}
} // namespace

bool runSelfTests(char* err, size_t cap) {
  if(err && cap) err[0] = '\0';
  TestContext t{err, cap, 0};
  struct TestHeap {
    TrendSeries* tr = nullptr; BalanceGuard* g = nullptr; BalanceGuard* rg = nullptr;
    TestHeap() { tr = static_cast<TrendSeries*>(calloc(1, sizeof(TrendSeries))); g = static_cast<BalanceGuard*>(calloc(1, sizeof(BalanceGuard))); rg = static_cast<BalanceGuard*>(calloc(1, sizeof(BalanceGuard))); }
    ~TestHeap() { free(tr); free(g); free(rg); }
  } heap;
  if(!err) { static char dummy[8]; err = dummy; cap = sizeof(dummy); t.err = err; t.cap = cap; }
  Settings s{};
  CHECK(t, validSettings(s) && s.volume == 50 && s.quietEnabled && s.quietStartMin == 1320 && s.quietEndMin == 480 && s.repeatMinutes == 60, "defaults");
  CHECK(t, !validRepeat(15) && !validRepeat(45) && validRepeat(0) && validRepeat(30) && validRepeat(60) && validRepeat(180), "repeat_values");
  Settings bad = s; bad.volume = 101; CHECK(t, !validSettings(bad), "volume_limit"); bad = s; bad.quietEndMin = 1440; CHECK(t, !validSettings(bad), "quiet_limit");
  CHECK(t, isQuiet(s, 23 * 60, true) && isQuiet(s, 0, true) && isQuiet(s, 7 * 60 + 59, true) && !isQuiet(s, 8 * 60, true) && !isQuiet(s, 12 * 60, true) && !isQuiet(s, 22 * 60, false), "quiet_overnight");
  Settings daytime = s; daytime.quietStartMin = 8 * 60; daytime.quietEndMin = 22 * 60;
  CHECK(t, isQuiet(daytime, 12 * 60, true) && !isQuiet(daytime, 7 * 60, true) && !isQuiet(daytime, 22 * 60, true), "quiet_same_day");
  daytime.quietStartMin = daytime.quietEndMin; CHECK(t, !isQuiet(daytime, 12 * 60, true), "quiet_equal_disabled"); Rule rr{}; rr.enabled = true; rr.runwayDays = 3; CHECK(t, validRule(rr), "rule_basic"); rr.lowEnabled = true; CHECK(t, !validRule(rr), "rule_low_needs_amount"); rr.lowMicros = 5 * M; CHECK(t, !validRule(rr), "rule_low_needs_currency"); strcpy(rr.currency, "CNY"); CHECK(t, validRule(rr), "rule_valid"); rr.lowMicros = kMaxThresholdMicros + 1; CHECK(t, !validRule(rr), "rule_limit"); rr.lowMicros = 1; rr.runwayDays = 100; CHECK(t, !validRule(rr), "rule_days_limit");

  if(!heap.tr || !heap.g || !heap.rg) return t.fail("selftest_alloc");
  TrendSeries& tr = *heap.tr; BalanceGuard& g = *heap.g; BalanceGuard& rg = *heap.rg;
  // Trend math
  add30m(tr, T0, 13, 100 * M, 0);
  TrendResult r = tr.compute(T0 + 6 * 3600u, true, 300);
  CHECK(t, r.valid && r.dailyBurnMicros == 0 && r.infinite && r.coveredSeconds == 21600 && r.sampleCount == 13, "trend_no_burn");
  tr.clear(); add30m(tr, T0, 13, 100 * M, -1 * M);
  r = tr.compute(T0 + 6 * 3600u, true, 300);
  CHECK(t, r.valid && !r.infinite && r.dailyBurnMicros == 48 * M && near(r.daysLeft, 88.0 / 48.0) && r.daysLeftMilli == 1833 && r.coveredSeconds == 21600 && r.spanSeconds == 21600, "trend_decline_burn");
  tr.clear(); for(int i = 0; i < 13; ++i) { int64_t v = 100 * M - i * M; if(i == 7) v = 104 * M; if(i > 7) v = 104 * M - (i - 7) * M; tr.addSample(T0 + i * 1800u, v); }
  r = tr.compute(T0 + 6 * 3600u, true, 300);
  CHECK(t, r.valid && r.dailyBurnMicros == 44 * M && near(r.daysLeft, 99.0 / 44.0, 0.003) && r.daysLeftMilli == 2250, "trend_topup_not_spend");
  tr.clear(); tr.addSample(T0, 100 * M); tr.addSample(T0 + 2 * 3600u, 98 * M); tr.addSample(T0 + 8 * 3600u, 96 * M);
  r = tr.compute(T0 + 8 * 3600u, true, 300); CHECK(t, !r.valid && r.reason == NeedMoreTime && r.coveredSeconds == 0, "trend_gap_breaks_coverage");
  tr.clear(); add30m(tr, T0, 13, 100 * M, -1 * M); add30m(tr, T0 + 10 * 3600u, 13, 100 * M, -1 * M);
  r = tr.compute(T0 + 16 * 3600u, true, 300);
  CHECK(t, r.valid && r.coveredSeconds == 43200 && r.spanSeconds == 57600 && r.dailyBurnMicros == 48 * M && r.daysLeftMilli == 1833, "trend_gap_excluded_from_rate");
  tr.clear(); add30m(tr, T0, 4, 100 * M, -1 * M); CHECK(t, !tr.compute(T0 + 3600u, true, 300).valid, "trend_sample_minimum");
  tr.clear(); add30m(tr, T0, 13, 100 * M, -1 * M); const TrendResult saved = tr.compute(T0 + 6 * 3600u, true, 300);
  CHECK(t, !tr.compute(T0 + 6 * 3600u, false, 300).valid && !tr.compute(T0 + 30 * 3600u, true, 300).valid, "trend_time_and_window"); tr.clear(); tr.addSample(T0, 100 * M); tr.addSample(T0, 90 * M); CHECK(t, tr.count == 1, "trend_duplicate_epoch"); tr.addSample(T0 + 30u, 95 * M); CHECK(t, tr.count == 1 && tr.samples[0].micros == 95 * M, "trend_coalesce_60s"); tr.addSample(T0 + 91u, 96 * M); CHECK(t, tr.count == 2, "trend_after_coalesce"); CHECK(t, !tr.addSample(T0 + 60u, 1), "trend_reject_out_of_order");
  tr.clear(); for(uint32_t i = 0; i < 520; ++i) tr.addSample(T0 + i * 60u, 100 * M); CHECK(t, tr.count == 512 && tr.dropped == 8, "trend_ring_capacity");

  // Alert lifecycle, de-duplication, ack and reminders
  CHECK(t, g.setSettings(s) && g.settings().repeatMinutes == 60, "guard_settings");
  Rule rule{}; rule.enabled = true; rule.lowEnabled = true; rule.lowMicros = 10 * M; strcpy(rule.currency, "CNY"); rule.runwayDays = 0;
  CHECK(t, g.setRule(1, rule), "rule_store"); g.setMonitored(1, true, T0);
  g.onFresh(1, T0, true, 10 * M, true, true, "CNY", 300);
  Profile* p = g.findProfile(1); CHECK(t, p && p->activeMask == 0, "low_strictly_below");
  g.onFresh(1, T0 + 60, true, 9 * M, true, true, "CNY", 300);
  CHECK(t, p && (p->activeMask & bitFor(LowBalance)) && !(p->ackedMask & bitFor(LowBalance)), "low_trigger");
  SoundDue d = g.soundDue(true, T0 + 60, 1000); CHECK(t, d.due && d.profileId == 1 && d.reason == LowBalance && !d.reminder, "low_sound_due");
  g.markDueSounded(true, T0 + 60, 1000); CHECK(t, !g.soundDue(true, T0 + 60 + 3599, 2000).due && g.soundDue(true, T0 + 60 + 3600, 2000).reminder, "repeat_60m_elapsed");
  Settings noRepeat = s; noRepeat.repeatMinutes = 0; CHECK(t, g.setSettings(noRepeat) && !g.soundDue(true, T0 + 100000, 100000).due, "repeat_off");
  g.setSettings(s); uint16_t acked = g.ackAll(true, T0 + 2000); CHECK(t, acked == 1 && !g.soundDue(true, T0 + 100000, 100000).due, "ack_suppresses_repeat");
  g.onFresh(1, T0 + 100000, true, 10400000, true, true, "CNY", 300);
  CHECK(t, p && (p->activeMask & bitFor(LowBalance)), "low_hysteresis_hold");
  g.onFresh(1, T0 + 100100, true, 10500000, true, true, "CNY", 300);
  CHECK(t, p && !(p->activeMask & bitFor(LowBalance)), "low_hysteresis_clear");
  g.onFresh(1, T0 + 100200, true, 9 * M, true, true, "CNY", 300);
  CHECK(t, p && (p->activeMask & bitFor(LowBalance)), "low_retrigger"); CHECK(t, g.soundDue(true, T0 + 100200, 5000).due, "retrigger_sounds");
  g.markDueSounded(true, T0 + 100200, 5000);
  // LowBalance outranks Stale when both first become due together.
  g.tick(T0 + 100200 + 901, 6000, true, 300); CHECK(t, p && (p->activeMask & bitFor(Stale)), "stale_after_threshold");
  // low was already marked, stale is newly due => stale tone now; a fresh low incident would outrank stale.
  d = g.soundDue(true, T0 + 100200 + 901, 6000); CHECK(t, d.due && d.reason == Stale, "stale_sound_due");
  g.markDueSounded(true, T0 + 100200 + 901, 6000);
  g.onFresh(1, T0 + 100200 + 950, true, 12 * M, true, true, "CNY", 300);
  CHECK(t, p && !(p->activeMask & (bitFor(LowBalance) | bitFor(Stale))), "fresh_clears_low_and_stale");
  g.onFresh(1, T0 + 100200 + 1000, true, 9 * M, true, true, "CNY", 300);
  CHECK(t, p && (p->activeMask & bitFor(LowBalance)), "low_rearm");
  g.tick(T0 + 100200 + 2100, 7000, true, 300); CHECK(t, p && (p->activeMask & bitFor(LowBalance) & p->activeMask) && (p->activeMask & bitFor(Stale)), "both_due_before_sound");
  d = g.soundDue(true, T0 + 100200 + 2100, 7000); CHECK(t, d.due && d.reason == LowBalance && d.reminder == false, "low_outranks_stale_new"); g.markDueSounded(true, T0 + 100200 + 2100, 7000); CHECK(t, !g.soundDue(true, T0 + 100200 + 2100, 7001).due, "mark_marks_all_due");

  // Currency mismatch and non-numeric/UNLIMITED never trigger low balance.
  Rule cny = rule; strcpy(cny.currency, "CNY"); g.setRule(2, cny); g.setMonitored(2, true, T0); g.onFresh(2, T0, true, 1 * M, true, true, "USD", 300); CHECK(t, g.findProfile(2)->activeMask == 0, "currency_mismatch");
  g.onFresh(2, T0 + 10, true, 0, false, true, "CNY", 300); CHECK(t, g.findProfile(2)->activeMask == 0, "non_numeric_no_low");

  // Auth and Unavailable transitions; fresh usable clears; low does not fire when unusable.
  g.onFresh(2, T0 + 20, true, 1 * M, true, true, "CNY", 300); CHECK(t, g.findProfile(2)->activeMask & bitFor(LowBalance), "low_before_auth"); g.markDueSounded(true,T0+20,8000); g.ackAll(true,T0+20);
  g.onAuthError(2); p = g.findProfile(2); CHECK(t, p && (p->activeMask == bitFor(Auth)), "auth_clears_numeric_and_triggers"); CHECK(t, g.soundDue(true,T0+21,8001).reason == Auth, "auth_due_priority"); g.markDueSounded(true,T0+21,8001);
  g.onFresh(2, T0 + 30, true, 1 * M, true, true, "CNY", 300); CHECK(t, p && !(p->activeMask & bitFor(Auth)), "fresh_clears_auth");
  g.setRule(2, cny); g.onFresh(2, T0 + 40, true, 1 * M, true, false, "CNY", 300); CHECK(t, p && (p->activeMask == bitFor(Unavailable)), "unusable_triggers_and_clears_low");
  g.onFresh(2, T0 + 50, true, 1 * M, true, true, "CNY", 300); CHECK(t, p && !(p->activeMask & bitFor(Unavailable)), "usable_clears_unavailable");

  // Stale exact threshold, RTC invalid fail-open (no stale evaluation), monitor without fresh.
  g.setRule(3, cny); g.setMonitored(3, true, T0); p = g.findProfile(3); g.onFresh(3, T0, true, 100 * M, true, true, "CNY", 300);
  g.tick(T0 + 900, 10, true, 300); CHECK(t, p && !(p->activeMask & bitFor(Stale)), "stale_exact_threshold_ok");
  g.tick(T0 + 901, 20, true, 300); CHECK(t, p && (p->activeMask & bitFor(Stale)), "stale_after_threshold");
  g.tick(T0 + 2000, 30, false, 300); CHECK(t, p && !(p->activeMask & bitFor(Stale)), "stale_no_time_no_judgement");
  g.onFresh(3, T0 + 2100, true, 100 * M, true, true, "CNY", 300); g.tick(T0 + 2100 + 600, 40, true, 1800); CHECK(t, p && !(p->activeMask & bitFor(Stale)), "stale_uses_3x_poll"); g.tick(T0 + 2100 + 5401, 50, true, 1800); CHECK(t, p && (p->activeMask & bitFor(Stale)), "stale_3x_poll_trigger");
  g.resetSession(3, T0 + 9000); g.tick(T0 + 9000 + 901, 60, true, 300); CHECK(t, p && (p->activeMask & bitFor(Stale)), "stale_monitor_without_fresh");
  g.setMonitored(3, false, T0 + 10000); CHECK(t, p && p->activeMask == 0, "unbind_clears_alerts");

  // Runway: decline triggers below 3 days, recovery at 1.2x hysteresis.
  Settings rs = s; rs.autoSound = true; rg.setSettings(rs); Rule rr2{}; rr2.enabled = true; rr2.runwayDays = 3; rg.setRule(7, rr2); rg.setMonitored(7, true, T0);
  int64_t bal = 100 * M; bool sawRunway = false; bool clearedRunway = false;
  for(int i = 0; i < 13; ++i) { rg.onFresh(7, T0 + i * 1800u, true, bal, true, true, "USD", 300); bal -= 1 * M; }
  Profile* rp = rg.findProfile(7); sawRunway = rp && (rp->activeMask & bitFor(LowRunway)); CHECK(t, sawRunway, "runway_decline_trigger");
  TrendResult trr = rg.trend(7, T0 + 6 * 3600u, true, 300); CHECK(t, trr.valid && trr.dailyBurnMicros == 48 * M && trr.daysLeftMilli == 1833, "runway_trend_result");
  rg.ackAll(true, T0 + 6 * 3600u);
  // Flat samples dilute observed daily burn; days-left rises and clears at >= 3.6 days.
  for(int i = 13; i < 50 && !clearedRunway; ++i) { rg.onFresh(7, T0 + i * 1800u, true, bal, true, true, "USD", 300); rp = rg.findProfile(7); clearedRunway = !(rp->activeMask & bitFor(LowRunway)); }
  CHECK(t, clearedRunway, "runway_hysteresis_clear");
  // Currency change resets trend to insufficient.
  rg.onFresh(7, T0 + 50 * 1800u, true, bal, true, true, "EUR", 300); CHECK(t, rg.trend(7, T0 + 50 * 1800u, true, 300).reason == NeedMoreSamples, "currency_change_resets_trend");

  // Events are emitted only for transitions/acks/clears.
  Event ev{}; int triggers = 0, acks = 0, clears = 0; while(g.popEvent(ev)) { if(ev.kind == EvTrigger) ++triggers; else if(ev.kind == EvAck) ++acks; else if(ev.kind == EvClear) ++clears; }
  CHECK(t, triggers > 0 && acks > 0 && clears > 0, "event_history");
  (void)saved; (void)M; (void)rr;
  return true;
}

} // namespace guardlogic
