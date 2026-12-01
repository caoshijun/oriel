#pragma once
// Stock markets shown as separate pages, one per UI language's home market (plus Hong Kong).
// Tencent's quote service answers US, China A-share, Hong Kong, Japan and Korea codes over
// plain HTTP in one request; Germany, France and Spain come from Yahoo Finance over HTTPS.
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace stocks {
constexpr int MARKET_COUNT = 8, MAX_PER_MARKET = 6;
enum Source : unsigned char { TENCENT = 0, YAHOO = 1 };
struct Market {
  const char *id;        // stable id used in settings and the web API
  const char *label;     // i18n key of the page title
  const char *currency;  // quote currency shown next to the title
  const char *zone;      // exchange time zone (IANA id present in zones.h)
  short open, close;     // regular session in exchange-local minutes, Mon-Fri
  Source source;
  const char *affix;     // Tencent prefix or Yahoo suffix
  unsigned char decimals;
  const char *defaults;  // pre-filled symbols for a fresh market
  const char *example;   // code formats shown in the web UI
};
static const Market markets[MARKET_COUNT] = {
    {"us", "market.us", "USD", "America/New_York", 570, 960, TENCENT, "us", 2,
     "TSLA,NIO,BABA,DIDIY,XPEV", "AAPL, TSLA, BRK.B"},
    {"cn", "market.cn", "CNY", "Asia/Shanghai", 570, 900, TENCENT, "", 2,
     "600519,000858,300750", "600519, 000858, SZ000001"},
    {"hk", "market.hk", "HKD", "Asia/Hong_Kong", 570, 960, TENCENT, "hk", 2,
     "00700,09988,03690", "00700, 9988, HSI"},
    {"jp", "market.jp", "JPY", "Asia/Tokyo", 540, 930, TENCENT, "jp", 0,
     "7203,6758,9984", "7203, 6758, 9984"},
    {"kr", "market.kr", "KRW", "Asia/Seoul", 540, 930, TENCENT, "kr", 0,
     "005930,000660,035420", "005930, 000660"},
    {"de", "market.de", "EUR", "Europe/Berlin", 540, 1050, YAHOO, ".DE", 2,
     "SAP,SIE,ALV", "SAP, SIE, ALV"},
    {"fr", "market.fr", "EUR", "Europe/Paris", 540, 1050, YAHOO, ".PA", 2,
     "MC,OR,TTE", "MC, OR, AIR"},
    {"es", "market.es", "EUR", "Europe/Madrid", 540, 1050, YAHOO, ".MC", 2,
     "SAN,ITX,IBE", "SAN, ITX, IBE"},
};
inline int index(const char *id) {
  if (id)
    for (int i = 0; i < MARKET_COUNT; ++i)
      if (!strcmp(markets[i].id, id)) return i;
  return -1;
}
inline bool allDigits(const char *s) {
  if (!*s) return false;
  for (; *s; ++s)
    if (!isdigit((unsigned char)*s)) return false;
  return true;
}
inline bool hasExchangePrefix(const char *s) {
  return !strncmp(s, "SH", 2) || !strncmp(s, "SZ", 2) || !strncmp(s, "BJ", 2);
}
// Symbols are stored upper-case, as typed (without the provider prefix).
inline bool valid(int market, const char *s) {
  const size_t n = strlen(s);
  if (market < 0 || market >= MARKET_COUNT || !n || n > 11) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = s[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
  }
  switch (market) {
    case 0: return s[0] >= 'A' && s[0] <= 'Z';                       // US: TSLA, BRK.B
    case 1: {                                                          // A-share: 600519, SZ000001
      const char *code = hasExchangePrefix(s) ? s + 2 : s;
      return strlen(code) == 6 && allDigits(code);
    }
    case 2: return (allDigits(s) && n <= 5) ||                         // HK: 00700, 9988, HSI
                   (n >= 2 && n <= 8 && strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ") == n);
    case 3: return n == 4 && isdigit((unsigned char)s[0]) &&           // Japan: 7203, 130A
                   isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[2]) &&
                   (isdigit((unsigned char)s[3]) || (s[3] >= 'A' && s[3] <= 'Z'));
    case 4: return n == 6 && allDigits(s);                             // Korea: 005930
    default: return true;                                              // Yahoo: SAP, AIR.PA
  }
}
// Code sent to the provider: Tencent wants a lower-case market prefix, Yahoo an exchange
// suffix (unless the user already typed one, e.g. AIR.PA).
inline void requestCode(int market, const char *s, char *out, size_t size) {
  const Market &m = markets[market];
  if (m.source == YAHOO) {
    if (strchr(s, '.')) snprintf(out, size, "%s", s);
    else snprintf(out, size, "%s%s", s, m.affix);
    return;
  }
  if (market == 1) {
    if (hasExchangePrefix(s)) {
      snprintf(out, size, "%c%c%s", tolower((unsigned char)s[0]), tolower((unsigned char)s[1]), s + 2);
      return;
    }
    // Shanghai: 6xxxxx shares, 5xxxxx funds, 900xxx B shares; Beijing: 4/8xxxxx, 92xxxx.
    const char *exchange = !strncmp(s, "92", 2) || s[0] == '4' || s[0] == '8' ? "bj"
                           : s[0] == '6' || s[0] == '5' || s[0] == '9'        ? "sh"
                                                                               : "sz";
    snprintf(out, size, "%s%s", exchange, s);
    return;
  }
  if (market == 2 && allDigits(s)) {
    snprintf(out, size, "hk%05d", atoi(s));
    return;
  }
  snprintf(out, size, "%s%s", m.affix, s);
}
}  // namespace stocks
