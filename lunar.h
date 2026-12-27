#pragma once

#include <stddef.h>
#include <stdint.h>

// Chinese lunisolar calendar date derived from the official Hong Kong Observatory
// Gregorian-Lunar conversion tables (1901-2100). Supported solar dates are
// 1901-02-19 through 2100-02-08; outside that range solarToLunar() returns false.
struct LunarDate {
  int16_t year = 0;   // lunar year (e.g. 2026)
  uint8_t month = 0;  // 1..12 (normal month number; leap month repeats its base number)
  uint8_t day = 0;    // 1..30
  bool leap = false;  // true only in a leap month
};

// `year/month/day` are a valid Gregorian local date. Does not trust malformed dates.
bool solarToLunar(int year, int month, int day, LunarDate& out);

// Full localized label, e.g. "农历十一月十九", "Lunar 11/19", "Lunar leap 6/1".
// Returns false (and writes a fallback if capacity permits) for an invalid LunarDate.
bool formatLunarZh(const LunarDate& date, char* out, size_t cap);
bool formatLunarEn(const LunarDate& date, char* out, size_t cap);

// Exposed for host-side validation; values are from the official HKO tables.
constexpr int kLunarFirstYear = 1901;
constexpr int kLunarLastYear = 2099;
constexpr int kLunarYearCount = kLunarLastYear - kLunarFirstYear + 1;
struct LunarYearEntry { uint16_t cny; uint8_t leapMonth; uint16_t month30Mask; };
extern const LunarYearEntry kLunarYears[kLunarYearCount];
