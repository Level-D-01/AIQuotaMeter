#include "money_utils.h"
#include <climits>
#include <cstdio>
#include <cstring>
#include <strings.h>
namespace moneyutil {
bool parse(const char* s, int64_t& micros) {
  if(!s) return false;
  while(*s == ' ' || *s == '\t') ++s;
  bool neg = false;
  if(*s == '-') { neg = true; ++s; } else if(*s == '+') ++s;
  int64_t whole = 0; int digits = 0;
  while(*s >= '0' && *s <= '9') { if(++digits > 15) return false; whole = whole * 10 + (*s - '0'); ++s; }
  if(digits == 0) return false;
  int64_t frac = 0; int fdig = 0;
  if(*s == '.') {
    ++s;
    while(*s >= '0' && *s <= '9' && fdig < 6) { frac = frac * 10 + (*s - '0'); ++fdig; ++s; }
    if(fdig == 0) return false;
    while(*s >= '0' && *s <= '9') { if(*s != '0') return false; ++s; }
  }
  while(*s == ' ' || *s == '\t') ++s;
  if(*s != '\0') return false;
  while(fdig < 6) { frac *= 10; ++fdig; }
  if(whole > (INT64_MAX - frac) / kScale) return false;
  micros = whole * kScale + frac;
  if(neg) micros = -micros;
  return true;
}
void format(int64_t micros, char* out, size_t cap) {
  if(!out || cap == 0) return;
  const bool neg = micros < 0;
  const uint64_t v = neg ? static_cast<uint64_t>(-micros) : static_cast<uint64_t>(micros);
  const uint64_t whole = v / kScale, frac = v % kScale;
  char f[8]; snprintf(f, sizeof(f), "%06llu", static_cast<unsigned long long>(frac));
  int end = 6; while(end > 2 && f[end - 1] == '0') --end; f[end] = '\0';
  snprintf(out, cap, "%s%llu.%s", neg ? "-" : "", static_cast<unsigned long long>(whole), f);
}
void normalizeCurrency(const char* unit, char* out, size_t cap) {
  if(!out || cap == 0) return;
  out[0] = '\0';
  if(!unit || !*unit) return;
  if(strcasecmp(unit, "USD") == 0) snprintf(out, cap, "USD");
  else if(strcasecmp(unit, "CNY") == 0 || strcasecmp(unit, "RMB") == 0) snprintf(out, cap, "CNY");
  else snprintf(out, cap, "%s", unit);
}
}
