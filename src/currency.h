#pragma once
#include <cmath>
#include <cstring>
namespace market {
constexpr int CURRENCY_COUNT = 10;
static const char *const currencyCodes[] = {
    "USDT", "USD", "CNY", "JPY", "EUR", "GBP", "CAD", "AUD", "HKD", "CHF"};
inline int currencyIndex(const char *code) {
  if (code)
    for (int i = 0; i < CURRENCY_COUNT; ++i)
      if (!strcmp(code, currencyCodes[i])) return i;
  return -1;
}
inline bool multiplier(int currency, bool bridgeValid, double usdtUsd,
                       bool fxValid, const double *usdRates, double &result) {
  if (currency < 0 || currency >= CURRENCY_COUNT) return false;
  if (!currency) { result = 1; return true; }
  if (!bridgeValid || !std::isfinite(usdtUsd) || usdtUsd <= 0) return false;
  if (currency == 1) { result = usdtUsd; return true; }
  if (!fxValid || !std::isfinite(usdRates[currency]) || usdRates[currency] <= 0)
    return false;
  result = usdtUsd * usdRates[currency];
  return std::isfinite(result) && result > 0;
}
}
