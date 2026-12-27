#include "lunar.h"

#include <stdio.h>
#include <string.h>

// Generated from the Hong Kong Observatory Gregorian-Lunar Calendar Conversion
// Tables (T1901e.txt ... T2100e.txt). cny = (month << 8) | day in the Gregorian
// calendar. month30Mask bit (slot-1) is 1 for a 30-day month, 0 for 29 days;
// slots follow lunar-month order with a leap month inserted after its base month.
// leapMonth is the repeated base month number (0 = no leap month).
const LunarYearEntry kLunarYears[kLunarYearCount] = {
  {0x0213u, 0, 0x0752u}, // 1901
  {0x0208u, 0, 0x0ea5u}, // 1902
  {0x011du, 5, 0x164au}, // 1903
  {0x0210u, 0, 0x064bu}, // 1904
  {0x0204u, 0, 0x0a9bu}, // 1905
  {0x0119u, 4, 0x1556u}, // 1906
  {0x020du, 0, 0x056au}, // 1907
  {0x0202u, 0, 0x0b59u}, // 1908
  {0x0116u, 2, 0x1752u}, // 1909
  {0x020au, 0, 0x0752u}, // 1910
  {0x011eu, 6, 0x1b25u}, // 1911
  {0x0212u, 0, 0x0b25u}, // 1912
  {0x0206u, 0, 0x0a4bu}, // 1913
  {0x011au, 5, 0x14abu}, // 1914
  {0x020eu, 0, 0x02adu}, // 1915
  {0x0203u, 0, 0x056bu}, // 1916
  {0x0117u, 2, 0x0b69u}, // 1917
  {0x020bu, 0, 0x0da9u}, // 1918
  {0x0201u, 7, 0x1d92u}, // 1919
  {0x0214u, 0, 0x0e92u}, // 1920
  {0x0208u, 0, 0x0d25u}, // 1921
  {0x011cu, 5, 0x1a4du}, // 1922
  {0x0210u, 0, 0x0a56u}, // 1923
  {0x0205u, 0, 0x02b6u}, // 1924
  {0x0118u, 4, 0x15b5u}, // 1925
  {0x020du, 0, 0x06d4u}, // 1926
  {0x0202u, 0, 0x0ea9u}, // 1927
  {0x0117u, 2, 0x1e92u}, // 1928
  {0x020au, 0, 0x0e92u}, // 1929
  {0x011eu, 6, 0x0d26u}, // 1930
  {0x0211u, 0, 0x052bu}, // 1931
  {0x0206u, 0, 0x0a57u}, // 1932
  {0x011au, 5, 0x12b6u}, // 1933
  {0x020eu, 0, 0x0b5au}, // 1934
  {0x0204u, 0, 0x06d4u}, // 1935
  {0x0118u, 3, 0x0ec9u}, // 1936
  {0x020bu, 0, 0x0749u}, // 1937
  {0x011fu, 7, 0x1693u}, // 1938
  {0x0213u, 0, 0x0a93u}, // 1939
  {0x0208u, 0, 0x052bu}, // 1940
  {0x011bu, 6, 0x0a5bu}, // 1941
  {0x020fu, 0, 0x0aadu}, // 1942
  {0x0205u, 0, 0x056au}, // 1943
  {0x0119u, 4, 0x1b55u}, // 1944
  {0x020du, 0, 0x0ba4u}, // 1945
  {0x0202u, 0, 0x0b49u}, // 1946
  {0x0116u, 2, 0x1a93u}, // 1947
  {0x020au, 0, 0x0a95u}, // 1948
  {0x011du, 7, 0x152du}, // 1949
  {0x0211u, 0, 0x0536u}, // 1950
  {0x0206u, 0, 0x0aadu}, // 1951
  {0x011bu, 5, 0x15aau}, // 1952
  {0x020eu, 0, 0x05b2u}, // 1953
  {0x0203u, 0, 0x0da5u}, // 1954
  {0x0118u, 3, 0x1d4au}, // 1955
  {0x020cu, 0, 0x0d4au}, // 1956
  {0x011fu, 8, 0x0a95u}, // 1957
  {0x0212u, 0, 0x0a97u}, // 1958
  {0x0208u, 0, 0x0556u}, // 1959
  {0x011cu, 6, 0x0ab5u}, // 1960
  {0x020fu, 0, 0x0ad5u}, // 1961
  {0x0205u, 0, 0x06d2u}, // 1962
  {0x0119u, 4, 0x0ea5u}, // 1963
  {0x020du, 0, 0x0ea5u}, // 1964
  {0x0202u, 0, 0x064au}, // 1965
  {0x0115u, 3, 0x0c97u}, // 1966
  {0x0209u, 0, 0x0a9bu}, // 1967
  {0x011eu, 7, 0x155au}, // 1968
  {0x0211u, 0, 0x056au}, // 1969
  {0x0206u, 0, 0x0b69u}, // 1970
  {0x011bu, 5, 0x1752u}, // 1971
  {0x020fu, 0, 0x0b52u}, // 1972
  {0x0203u, 0, 0x0b25u}, // 1973
  {0x0117u, 4, 0x164bu}, // 1974
  {0x020bu, 0, 0x0a4bu}, // 1975
  {0x011fu, 8, 0x14abu}, // 1976
  {0x0212u, 0, 0x02adu}, // 1977
  {0x0207u, 0, 0x056du}, // 1978
  {0x011cu, 6, 0x0b69u}, // 1979
  {0x0210u, 0, 0x0da9u}, // 1980
  {0x0205u, 0, 0x0d92u}, // 1981
  {0x0119u, 4, 0x1d25u}, // 1982
  {0x020du, 0, 0x0d25u}, // 1983
  {0x0202u, 10, 0x1a4du}, // 1984
  {0x0214u, 0, 0x0a56u}, // 1985
  {0x0209u, 0, 0x02b6u}, // 1986
  {0x011du, 6, 0x05b5u}, // 1987
  {0x0211u, 0, 0x06d5u}, // 1988
  {0x0206u, 0, 0x0ea9u}, // 1989
  {0x011bu, 5, 0x1e92u}, // 1990
  {0x020fu, 0, 0x0e92u}, // 1991
  {0x0204u, 0, 0x0d26u}, // 1992
  {0x0117u, 3, 0x0a56u}, // 1993
  {0x020au, 0, 0x0a57u}, // 1994
  {0x011fu, 8, 0x14d6u}, // 1995
  {0x0213u, 0, 0x035au}, // 1996
  {0x0207u, 0, 0x06d5u}, // 1997
  {0x011cu, 5, 0x16c9u}, // 1998
  {0x0210u, 0, 0x0749u}, // 1999
  {0x0205u, 0, 0x0693u}, // 2000
  {0x0118u, 4, 0x152bu}, // 2001
  {0x020cu, 0, 0x052bu}, // 2002
  {0x0201u, 0, 0x0a5bu}, // 2003
  {0x0116u, 2, 0x155au}, // 2004
  {0x0209u, 0, 0x056au}, // 2005
  {0x011du, 7, 0x1b55u}, // 2006
  {0x0212u, 0, 0x0ba4u}, // 2007
  {0x0207u, 0, 0x0b49u}, // 2008
  {0x011au, 5, 0x1a93u}, // 2009
  {0x020eu, 0, 0x0a95u}, // 2010
  {0x0203u, 0, 0x052du}, // 2011
  {0x0117u, 4, 0x0aadu}, // 2012
  {0x020au, 0, 0x0ab5u}, // 2013
  {0x011fu, 9, 0x15aau}, // 2014
  {0x0213u, 0, 0x05d2u}, // 2015
  {0x0208u, 0, 0x0da5u}, // 2016
  {0x011cu, 6, 0x1d4au}, // 2017
  {0x0210u, 0, 0x0d4au}, // 2018
  {0x0205u, 0, 0x0c95u}, // 2019
  {0x0119u, 4, 0x152eu}, // 2020
  {0x020cu, 0, 0x0556u}, // 2021
  {0x0201u, 0, 0x0ab5u}, // 2022
  {0x0116u, 2, 0x15b2u}, // 2023
  {0x020au, 0, 0x06d2u}, // 2024
  {0x011du, 6, 0x0ea5u}, // 2025
  {0x0211u, 0, 0x0725u}, // 2026
  {0x0206u, 0, 0x064bu}, // 2027
  {0x011au, 5, 0x0c97u}, // 2028
  {0x020du, 0, 0x0cabu}, // 2029
  {0x0203u, 0, 0x055au}, // 2030
  {0x0117u, 3, 0x0ad6u}, // 2031
  {0x020bu, 0, 0x0b69u}, // 2032
  {0x011fu, 11, 0x1752u}, // 2033
  {0x0213u, 0, 0x0b52u}, // 2034
  {0x0208u, 0, 0x0b25u}, // 2035
  {0x011cu, 6, 0x1a4bu}, // 2036
  {0x020fu, 0, 0x0a4bu}, // 2037
  {0x0204u, 0, 0x04abu}, // 2038
  {0x0118u, 5, 0x055bu}, // 2039
  {0x020cu, 0, 0x05adu}, // 2040
  {0x0201u, 0, 0x0b6au}, // 2041
  {0x0116u, 2, 0x1b52u}, // 2042
  {0x020au, 0, 0x0d92u}, // 2043
  {0x011eu, 7, 0x1d25u}, // 2044
  {0x0211u, 0, 0x0d25u}, // 2045
  {0x0206u, 0, 0x0a55u}, // 2046
  {0x011au, 5, 0x14adu}, // 2047
  {0x020eu, 0, 0x04b6u}, // 2048
  {0x0202u, 0, 0x05b5u}, // 2049
  {0x0117u, 3, 0x0daau}, // 2050
  {0x020bu, 0, 0x0ec9u}, // 2051
  {0x0201u, 8, 0x1e92u}, // 2052
  {0x0213u, 0, 0x0e92u}, // 2053
  {0x0208u, 0, 0x0d26u}, // 2054
  {0x011cu, 6, 0x0a56u}, // 2055
  {0x020fu, 0, 0x0a57u}, // 2056
  {0x0204u, 0, 0x0556u}, // 2057
  {0x0118u, 4, 0x06d5u}, // 2058
  {0x020cu, 0, 0x0755u}, // 2059
  {0x0202u, 0, 0x0749u}, // 2060
  {0x0115u, 3, 0x0e93u}, // 2061
  {0x0209u, 0, 0x0693u}, // 2062
  {0x011du, 7, 0x152bu}, // 2063
  {0x0211u, 0, 0x052bu}, // 2064
  {0x0205u, 0, 0x0a5bu}, // 2065
  {0x011au, 5, 0x155au}, // 2066
  {0x020eu, 0, 0x056au}, // 2067
  {0x0203u, 0, 0x0b65u}, // 2068
  {0x0117u, 4, 0x174au}, // 2069
  {0x020bu, 0, 0x0b4au}, // 2070
  {0x011fu, 8, 0x1a95u}, // 2071
  {0x0213u, 0, 0x0a95u}, // 2072
  {0x0207u, 0, 0x052du}, // 2073
  {0x011bu, 6, 0x0aadu}, // 2074
  {0x020fu, 0, 0x0ab5u}, // 2075
  {0x0205u, 0, 0x05aau}, // 2076
  {0x0118u, 4, 0x0ba5u}, // 2077
  {0x020cu, 0, 0x0da5u}, // 2078
  {0x0202u, 0, 0x0d4au}, // 2079
  {0x0116u, 3, 0x1c95u}, // 2080
  {0x0209u, 0, 0x0c96u}, // 2081
  {0x011du, 7, 0x194eu}, // 2082
  {0x0211u, 0, 0x0556u}, // 2083
  {0x0206u, 0, 0x0ab5u}, // 2084
  {0x011au, 5, 0x15b2u}, // 2085
  {0x020eu, 0, 0x06d2u}, // 2086
  {0x0203u, 0, 0x0ea5u}, // 2087
  {0x0118u, 4, 0x0e4au}, // 2088
  {0x020au, 0, 0x068bu}, // 2089
  {0x011eu, 8, 0x0c97u}, // 2090
  {0x0212u, 0, 0x04abu}, // 2091
  {0x0207u, 0, 0x055bu}, // 2092
  {0x011bu, 6, 0x0ad6u}, // 2093
  {0x020fu, 0, 0x0b6au}, // 2094
  {0x0205u, 0, 0x0752u}, // 2095
  {0x0119u, 4, 0x1725u}, // 2096
  {0x020cu, 0, 0x0b45u}, // 2097
  {0x0201u, 0, 0x0a8bu}, // 2098
  {0x0115u, 2, 0x149bu}, // 2099
};

namespace {

// Howard Hinnant's civil-date to integer ordinal (days since 1970-01-01).
int32_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2 ? 1 : 0;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const int mp = static_cast<int>(m) + (m > 2 ? -3 : 9);
  const unsigned doy = static_cast<unsigned>((153 * mp + 2) / 5) + d - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  return era * 146097 + static_cast<int32_t>(doe) - 719468;
}

bool leapGregorian(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }
int daysInMonth(int y, int m) {
  static const uint8_t kDays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  if(m < 1 || m > 12) return 0;
  return m == 2 && leapGregorian(y) ? 29 : kDays[m - 1];
}
int32_t cnyOrdinal(int idx) {
  const LunarYearEntry& e = kLunarYears[idx];
  return daysFromCivil(kLunarFirstYear + idx, static_cast<unsigned>((e.cny >> 8) & 0xff), static_cast<unsigned>(e.cny & 0xff));
}

const char* const kMonths[] = {"", "正月", "二月", "三月", "四月", "五月", "六月", "七月", "八月", "九月", "十月", "冬月", "腊月"};
const char* const kDays[] = {"", "初一", "初二", "初三", "初四", "初五", "初六", "初七", "初八", "初九", "初十",
  "十一", "十二", "十三", "十四", "十五", "十六", "十七", "十八", "十九", "二十",
  "廿一", "廿二", "廿三", "廿四", "廿五", "廿六", "廿七", "廿八", "廿九", "三十"};

} // namespace

bool solarToLunar(int year, int month, int day, LunarDate& out) {
  out = LunarDate{};
  if(year < kLunarFirstYear || year > kLunarLastYear + 1) return false;
  if(month < 1 || month > 12) return false;
  if(day < 1 || day > daysInMonth(year, month)) return false;
  const int32_t ordinal = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
  if(ordinal < cnyOrdinal(0)) return false;
  // Upper bound: one day before the next lunar new year after the final table year.
  const LunarYearEntry& last = kLunarYears[kLunarYearCount - 1];
  unsigned total = 0; const int lastSlots = last.leapMonth ? 13 : 12;
  for(int s = 0; s < lastSlots; ++s) total += ((last.month30Mask >> s) & 1u) ? 30u : 29u;
  if(ordinal >= cnyOrdinal(kLunarYearCount - 1) + static_cast<int32_t>(total)) return false;

  int idx = year - kLunarFirstYear;
  if(idx >= kLunarYearCount) idx = kLunarYearCount - 1;
  while(idx > 0 && ordinal < cnyOrdinal(idx)) --idx;
  while(idx + 1 < kLunarYearCount && ordinal >= cnyOrdinal(idx + 1)) ++idx;
  int n = ordinal - cnyOrdinal(idx);
  const LunarYearEntry& e = kLunarYears[idx];
  const int slots = e.leapMonth ? 13 : 12;
  int slot = 1;
  for(; slot <= slots; ++slot) {
    const int len = ((e.month30Mask >> (slot - 1)) & 1u) ? 30 : 29;
    if(n < len) break;
    n -= len;
  }
  if(slot > slots) return false;
  uint8_t actual = static_cast<uint8_t>(slot); bool isLeap = false;
  if(e.leapMonth != 0) {
    if(slot == e.leapMonth + 1) { actual = e.leapMonth; isLeap = true; }
    else if(slot > e.leapMonth + 1) actual = static_cast<uint8_t>(slot - 1);
  }
  out.year = static_cast<int16_t>(kLunarFirstYear + idx);
  out.month = actual; out.day = static_cast<uint8_t>(n + 1); out.leap = isLeap;
  return true;
}

bool formatLunarZh(const LunarDate& date, char* out, size_t cap) {
  if(!out || cap == 0) return false;
  if(date.month < 1 || date.month > 12 || date.day < 1 || date.day > 30) { snprintf(out, cap, "农历 --"); return false; }
  snprintf(out, cap, "农历%s%s%s", date.leap ? "闰" : "", kMonths[date.month], kDays[date.day]);
  return true;
}

bool formatLunarEn(const LunarDate& date, char* out, size_t cap) {
  if(!out || cap == 0) return false;
  if(date.month < 1 || date.month > 12 || date.day < 1 || date.day > 30) { snprintf(out, cap, "Lunar --"); return false; }
  snprintf(out, cap, "Lunar %s%u/%u", date.leap ? "leap " : "", static_cast<unsigned>(date.month), static_cast<unsigned>(date.day));
  return true;
}
