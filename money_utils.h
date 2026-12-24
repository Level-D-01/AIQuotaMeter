#pragma once
#include <stdint.h>
#include <stddef.h>
namespace moneyutil {
constexpr int64_t kScale = 1000000;
// Parses decimal text into signed micro-units; refuses sub-micro fractions and overflow.
bool parse(const char* s, int64_t& micros);
// Formats micros with 2..6 fractional digits (trailing zeros trimmed).
void format(int64_t micros, char* out, size_t cap);
// Maps common provider currency aliases; unknown nonempty units are copied (bounded).
void normalizeCurrency(const char* unit, char* out, size_t cap);
}
