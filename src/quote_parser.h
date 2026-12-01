#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tracker {
struct QuoteValues {
  double price = 0, change = 0, percent = 0;
  char time[24] = {};
};
inline bool field(const char *begin, const char *end, int index, char *out,
                  size_t capacity) {
  const char *p = begin;
  for (int i = 0; i < index; i++) {
    p = static_cast<const char *>(memchr(p, '~', end - p));
    if (!p)
      return false;
    ++p;
  }
  const char *q = static_cast<const char *>(memchr(p, '~', end - p));
  if (!q)
    q = end;
  size_t n = q - p;
  if (!n || n >= capacity)
    return false;
  memcpy(out, p, n);
  out[n] = 0;
  return true;
}
inline bool numeric(const char *text, double &value) {
  char *end = nullptr;
  value = strtod(text, &end);
  return end != text && !*end && std::isfinite(value);
}
// Normalises Tencent's time stamps ("2026-11-06 16:00:01", "2026/11/06 16:08:54" or the
// A-share form "20261106161458") to "YYYY-MM-DD HH:MM:SS".
inline bool normaliseTime(const char *raw, char *out, size_t size) {
  if (size < 20) return false;
  const size_t n = strlen(raw);
  if (n == 19 && (raw[4] == '-' || raw[4] == '/') && raw[10] == ' ') {
    memcpy(out, raw, 20);
    out[4] = out[7] = '-';
    return true;
  }
  if (n == 14) {
    for (size_t i = 0; i < n; ++i)
      if (raw[i] < '0' || raw[i] > '9') return false;
    snprintf(out, size, "%.4s-%.2s-%.2s %.2s:%.2s:%.2s", raw, raw + 4, raw + 6, raw + 8,
             raw + 10, raw + 12);
    return true;
  }
  return false;
}
// Parses one Tencent quote "v_<code>=\"..~price~..\"" (code as requested, e.g. sh600519).
inline bool parseQuoteCode(const char *body, const char *code, QuoteValues &out) {
  char prefix[40];
  snprintf(prefix, sizeof(prefix), "v_%s=\"", code);
  const char *begin = strstr(body, prefix);
  if (!begin)
    return false;
  begin += strlen(prefix);
  const char *end = strchr(begin, '"');
  if (!end)
    return false;
  char value[48];
  QuoteValues parsed;
  if (!field(begin, end, 3, value, sizeof(value)) ||
      !numeric(value, parsed.price) || parsed.price <= 0)
    return false;
  if (!field(begin, end, 31, value, sizeof(value)) ||
      !numeric(value, parsed.change))
    return false;
  if (!field(begin, end, 32, value, sizeof(value)) ||
      !numeric(value, parsed.percent))
    return false;
  if (!field(begin, end, 30, value, sizeof(value)) ||
      !normaliseTime(value, parsed.time, sizeof(parsed.time)))
    return false;
  out = parsed;
  return true;
}
// US symbols keep their original entry point.
inline bool parseQuote(const char *body, const char *symbol, QuoteValues &out) {
  char code[24];
  snprintf(code, sizeof(code), "us%s", symbol);
  return parseQuoteCode(body, code, out);
}
inline bool validSymbol(const char *s) {
  size_t n = strlen(s);
  if (!n || n > 11 || s[0] < 'A' || s[0] > 'Z')
    return false;
  for (size_t i = 1; i < n; i++)
    if (!((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9') ||
          s[i] == '.' || s[i] == '-'))
      return false;
  return true;
}
} // namespace tracker
