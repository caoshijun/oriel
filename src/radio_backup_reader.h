#pragma once
// Reads a radio backup ({"format":"oriel-radio-backup","volume":n,"categories":[{"name",
// "stations":[{"name","url","codec","favorite"}]}]}) one value at a time, so a file of
// 8 x 100 stations is read with a few hundred bytes of memory. Keys may come in any order,
// except that "format" must come before "categories". Unknown keys are skipped.
// Source: int read(uint8_t *buffer, size_t size). Sink:
//   void beginCategory(int index);                       // index 0..
//   void station(int index, const BackupStation &s);     // as read: the sink checks it
//   void endCategory(int index, const char *name);       // name "" when missing or too long
//   void volume(int value);
//   bool failed();                                        // stop reading (the sink's own error)
#include <cstdint>
#include <cstring>
#include <cstdlib>

namespace radiobackup {
constexpr size_t NAME_CAP = 40, URL_CAP = 256;
struct BackupStation {
  char name[NAME_CAP] = "";
  char url[URL_CAP] = "";
  uint8_t codec = 0;  // 0 auto, 1 mp3, 2 aac
  bool favorite = false;
  bool tooLong = false;  // the name or URL did not fit: the sink should skip it
};
enum class Result { OK, SYNTAX, NOT_BACKUP };

template <class Source>
class Reader {
 public:
  explicit Reader(Source &source) : source_(source) {}
  int peek() {
    if (pos_ >= len_) {
      const int got = source_.read(buf_, sizeof(buf_));
      len_ = got > 0 ? got : 0;
      pos_ = 0;
      if (!len_) return -1;
    }
    return buf_[pos_];
  }
  int get() { const int c = peek(); if (c >= 0) ++pos_; return c; }
  void space() { for (int c = peek(); c == ' ' || c == '\n' || c == '\r' || c == '\t'; c = peek()) get(); }
  void bom() { if (peek() == 0xEF) { get(); if (get() != 0xBB || get() != 0xBF) bad_ = true; } }
  bool take(char c) { space(); if (peek() != c) return false; get(); return true; }
  bool bad() const { return bad_; }
  void fail() { bad_ = true; }
  // A string into out (UTF-8, at most cap - 1 bytes); cut is set when it was longer.
  bool string(char *out, size_t cap, bool &cut) {
    cut = false;
    size_t n = 0;
    space();
    if (get() != '"') return error();
    auto put = [&](uint32_t c) {
      char b[4]; size_t k;
      if (c < 0x80) { b[0] = char(c); k = 1; }
      else if (c < 0x800) { b[0] = char(0xC0 | c >> 6); b[1] = char(0x80 | (c & 63)); k = 2; }
      else if (c < 0x10000) { b[0] = char(0xE0 | c >> 12); b[1] = char(0x80 | (c >> 6 & 63)); b[2] = char(0x80 | (c & 63)); k = 3; }
      else { b[0] = char(0xF0 | c >> 18); b[1] = char(0x80 | (c >> 12 & 63)); b[2] = char(0x80 | (c >> 6 & 63)); b[3] = char(0x80 | (c & 63)); k = 4; }
      if (n + k < cap) { memcpy(out + n, b, k); n += k; } else cut = true;
    };
    for (;;) {
      int c = get();
      if (c < 0 || c < 0x20) return error();
      if (c == '"') break;
      if (c != '\\') {
        if (n + 1 < cap) out[n++] = char(c); else cut = true;
        continue;
      }
      c = get();
      switch (c) {
        case '"': case '\\': case '/': put(uint32_t(c)); break;
        case 'b': put(8); break;
        case 'f': put(12); break;
        case 'n': put(10); break;
        case 'r': put(13); break;
        case 't': put(9); break;
        case 'u': {
          uint32_t u = 0;
          if (!hex4(u)) return error();
          if (u >= 0xD800 && u < 0xDC00) {  // a surrogate pair
            uint32_t low = 0;
            if (get() != '\\' || get() != 'u' || !hex4(low) || low < 0xDC00 || low > 0xDFFF) return error();
            u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
          }
          put(u);
          break;
        }
        default: return error();
      }
    }
    if (cap) out[n] = 0;
    return true;
  }
  bool number(long &value) {
    space();
    char text[24];
    size_t n = 0;
    for (int c = peek(); c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E' || (c >= '0' && c <= '9'); c = peek()) {
      if (n + 1 < sizeof(text)) text[n++] = char(get()); else get();
    }
    if (!n) return error();
    text[n] = 0;
    value = strtol(text, nullptr, 10);
    return true;
  }
  bool word(const char *w) { for (; *w; ++w) if (get() != *w) return error(); return true; }
  bool boolean(bool &value) {
    space();
    if (peek() == 't') { value = true; return word("true"); }
    if (peek() == 'f') { value = false; return word("false"); }
    return skip(0);  // anything else counts as false
  }
  // Skips one value of any kind.
  bool skip(int depth) {
    if (depth > 16) return error();
    space();
    const int c = peek();
    if (c == '"') { char sink[1]; bool cut; return string(sink, 1, cut); }
    if (c == '{' || c == '[') {
      get();
      const char close = c == '{' ? '}' : ']';
      if (take(close)) return true;
      do {
        if (c == '{') { char key[1]; bool cut; if (!string(key, 1, cut) || !take(':')) return error(); }
        if (!skip(depth + 1)) return false;
      } while (take(','));
      return take(close) || error();
    }
    if (c == 't') return word("true");
    if (c == 'f') return word("false");
    if (c == 'n') return word("null");
    long ignored;
    return number(ignored);
  }

 private:
  Source &source_;
  uint8_t buf_[256];
  size_t len_ = 0, pos_ = 0;
  bool bad_ = false;
  bool error() { bad_ = true; return false; }
  bool hex4(uint32_t &u) {
    for (int i = 0; i < 4; ++i) {
      const int c = get();
      const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
      if (v < 0) return false;
      u = u << 4 | uint32_t(v);
    }
    return true;
  }
};

// Walks a whole backup, calling the sink. Objects are read key by key.
template <class Source, class Sink>
class Walker {
 public:
  Walker(Source &source, Sink &sink) : in_(source), sink_(sink) {}
  Result run() {
    in_.bom();
    const bool ok = top();
    if (!backup_) return Result::NOT_BACKUP;  // not ours, or broken before saying so
    if (!ok || in_.bad()) return Result::SYNTAX;
    in_.space();
    return in_.peek() < 0 ? Result::OK : Result::SYNTAX;
  }

 private:
  Reader<Source> in_;
  Sink &sink_;
  bool backup_ = false;
  int categories_ = 0;

  // "{" or "[" already taken: true when the container is empty (and closed).
  bool key(char *out, size_t cap) {
    bool cut;
    if (!in_.string(out, cap, cut) || !in_.take(':')) return false;
    if (cut) out[0] = 0;
    return true;
  }
  bool top() {
    if (!in_.take('{')) return false;
    if (in_.take('}')) return true;
    do {
      char k[24];
      if (!key(k, sizeof(k))) return false;
      bool ok;
      if (!strcmp(k, "format")) {
        char format[24];
        bool cut;
        ok = in_.string(format, sizeof(format), cut);
        backup_ = ok && !cut && !strcmp(format, "oriel-radio-backup");
      } else if (!strcmp(k, "volume")) {
        long v;
        ok = in_.number(v);
        if (ok && v >= 0 && v <= 100) sink_.volume(int(v));
      } else if (!strcmp(k, "categories")) {
        if (!backup_) { in_.fail(); return false; }
        ok = categoryList();
      } else ok = in_.skip(0);
      if (!ok || sink_.failed()) return false;
    } while (in_.take(','));
    return in_.take('}');
  }
  bool categoryList() {
    if (!in_.take('[')) return false;
    if (in_.take(']')) return true;
    do { if (!category() || sink_.failed()) return false; } while (in_.take(','));
    return in_.take(']');
  }
  bool category() {
    const int index = categories_++;
    char name[NAME_CAP] = "";
    sink_.beginCategory(index);
    if (!in_.take('{')) return false;
    if (!in_.take('}')) {
      do {
        char k[24];
        if (!key(k, sizeof(k))) return false;
        bool ok;
        if (!strcmp(k, "name")) {
          bool cut;
          ok = in_.string(name, sizeof(name), cut);
          if (cut) name[0] = 0;
        } else if (!strcmp(k, "stations")) ok = stationList(index);
        else ok = in_.skip(0);
        if (!ok || sink_.failed()) return false;
      } while (in_.take(','));
      if (!in_.take('}')) return false;
    }
    sink_.endCategory(index, name);
    return true;
  }
  bool stationList(int index) {
    if (!in_.take('[')) return false;
    if (in_.take(']')) return true;
    do { if (!station(index) || sink_.failed()) return false; } while (in_.take(','));
    return in_.take(']');
  }
  bool station(int index) {
    BackupStation s;
    if (!in_.take('{')) return false;
    if (!in_.take('}')) {
      do {
        char k[24];
        if (!key(k, sizeof(k))) return false;
        bool ok, cut = false;
        if (!strcmp(k, "name")) { ok = in_.string(s.name, sizeof(s.name), cut); s.tooLong = s.tooLong || cut; }
        else if (!strcmp(k, "url")) { ok = in_.string(s.url, sizeof(s.url), cut); s.tooLong = s.tooLong || cut; }
        else if (!strcmp(k, "favorite")) ok = in_.boolean(s.favorite);
        else if (!strcmp(k, "codec")) {
          char codec[8];
          ok = in_.string(codec, sizeof(codec), cut);
          s.codec = !strcmp(codec, "mp3") ? 1 : !strcmp(codec, "aac") ? 2 : 0;
        } else ok = in_.skip(0);
        if (!ok) return false;
      } while (in_.take(','));
      if (!in_.take('}')) return false;
    }
    sink_.station(index, s);
    return true;
  }
};
template <class Source, class Sink>
Result read(Source &source, Sink &sink) {
  Walker<Source, Sink> walker(source, sink);
  return walker.run();
}
}  // namespace radiobackup
