#pragma once
// Path checks for the SD card, kept apart from the card driver so a host test can use them.
#include <cstring>
namespace sdcard {
constexpr size_t MAX_PATH = 200;
// Turns a client path into a clean absolute one ("/mp3/a b.mp3"): collapses repeated
// slashes, drops a trailing slash and refuses "..", ".", backslashes, control characters,
// FAT's reserved characters and paths over MAX_PATH bytes. "" and "/" give "/".
inline bool cleanPath(const char *in, String &out) {
  out = "/";
  if (!in) return true;
  String part;
  auto flush = [&]() -> bool {
    if (part.isEmpty()) return true;
    if (part == "." || part == "..") return false;
    if (part.endsWith(" ") || part.endsWith(".")) return false;  // FAT drops these silently
    if (out.length() > 1) out += '/';
    out += part;
    part = "";
    return true;
  };
  for (const char *p = in; *p; ++p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == '/') {
      if (!flush()) return false;
      continue;
    }
    if (c < 0x20 || c == 0x7f || strchr("\\:*?\"<>|", c)) return false;
    part += char(c);
  }
  if (!flush()) return false;
  return out.length() <= MAX_PATH;
}
// Orders names as people expect: case is ignored and runs of digits compare by value
// ("2" before "10"). Negative, zero or positive like strcmp.
inline int naturalCompare(const char *p, const char *q) {
  auto digit = [](char c) { return c >= '0' && c <= '9'; };
  auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
  while (*p && *q) {
    if (digit(*p) && digit(*q)) {
      while (*p == '0') ++p;
      while (*q == '0') ++q;
      const char *pe = p, *qe = q;
      while (digit(*pe)) ++pe;
      while (digit(*qe)) ++qe;
      if (pe - p != qe - q) return pe - p < qe - q ? -1 : 1;
      for (; p < pe; ++p, ++q) if (*p != *q) return *p < *q ? -1 : 1;
      continue;
    }
    const char x = lower(*p), y = lower(*q);
    if (x != y) return (unsigned char)x < (unsigned char)y ? -1 : 1;
    ++p, ++q;
  }
  return *p ? 1 : *q ? -1 : 0;
}
}  // namespace sdcard
