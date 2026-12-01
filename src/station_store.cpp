#include "station_store.h"
#include "serial_log.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <fcntl.h>
#include <functional>
#include <sys/stat.h>
#include <unistd.h>

// Files are read and written with POSIX calls on the VFS path: no stdio buffer per open file,
// which matters while a stream plays and the heap is down to a few KB.
namespace radio {
namespace store {
namespace {
#ifndef RADIO_STORE_ROOT  // a host test points this at a temporary folder
#define RADIO_STORE_ROOT "/littlefs/rc"
#endif
constexpr const char *ROOT = RADIO_STORE_ROOT;
constexpr const char *INDEX = RADIO_STORE_ROOT "/index.json";
constexpr const char *IMPORT = RADIO_STORE_ROOT "/import.tmp";
constexpr const char *REWRITE = RADIO_STORE_ROOT "/rewrite.tmp";
constexpr const char *LEGACY = "/radio.json";  // the full firmware's list (LittleFS path)
constexpr uint32_t SPARE = 8192;                // free bytes kept for LittleFS itself
constexpr int LINE = 320;

// Written on the first start (and after a factory reset): group 0 is the English category,
// group 1 the Chinese one. Codec 0: detected from the stream.
struct Preset { uint8_t group; const char *name, *url; uint8_t codec; };
const Preset PRESETS[] = {
    {0, "CBC Radio 1 (BC/Vancouver)", "http://playerservices.streamtheworld.com/pls/CBU2FM_CBC.pls", 0},
    {0, "BBC", "http://lsn.lv/bbcradio.m3u8?station=bbc_world_service&bitrate=96000", 0},
    {0, "Classic Music", "http://media-ice.musicradio.com/ClassicFMMP3", 0},
    {1, "CNR\xE4\xB8\xAD\xE5\x9B\xBD\xE4\xB9\x8B\xE5\xA3\xB0", "http://ngcdn001.cnr.cn/live/zgzs/index.m3u8", 0},  // CNR中国之声
    {1, "CRI\xE5\x8D\x8E\xE8\xAF\xAD\xE7\x8E\xAF\xE7\x90\x83", "http://sk.cri.cn/hyhq.m3u8", 0},  // CRI华语环球
    {1, "\xE5\x8C\x97\xE4\xBA\xAC\xE4\xBA\xA4\xE9\x80\x9A\xE5\xB9\xBF\xE6\x92\xAD",  // 北京交通广播
     "http://live.ximalaya.com/radio-first-page-app/live/93/64.m3u8", 0},
};

SemaphoreHandle_t mutex = nullptr;
bool mounted = false;
Category cats[MAX_CATEGORIES];
int catCount = 0;
uint16_t nextId = 1;
int savedVolume = 60;
Last lastPlayed;
// Import in progress.
int importFd = -1;
uint8_t importCategory = 0;
uint8_t importCount = 0;
uint16_t importFirstId = 0;

struct Lock {
  Lock() { if (mutex) xSemaphoreTakeRecursive(mutex, portMAX_DELAY); }
  ~Lock() { if (mutex) xSemaphoreGiveRecursive(mutex); }
};

void pathOf(uint8_t category, char *out, size_t size) { snprintf(out, size, "%s/%u.txt", ROOT, unsigned(category)); }
Category *catById(uint8_t id) {
  for (int i = 0; i < catCount; ++i)
    if (cats[i].id == id) return &cats[i];
  return nullptr;
}
int catIndex(uint8_t id) {
  for (int i = 0; i < catCount; ++i)
    if (cats[i].id == id) return i;
  return -1;
}

// Reads a file line by line through a small buffer.
class Reader {
  int fd_;
  char buffer_[256];
  int length_ = 0, position_ = 0;

 public:
  explicit Reader(const char *path) : fd_(::open(path, O_RDONLY)) {}
  ~Reader() { if (fd_ >= 0) ::close(fd_); }
  bool ok() const { return fd_ >= 0; }
  // Next line without its line break (cut to size - 1); false at the end of the file.
  bool line(char *out, size_t size) {
    size_t n = 0;
    bool any = false;
    for (;;) {
      if (position_ >= length_) {
        length_ = fd_ >= 0 ? ::read(fd_, buffer_, sizeof(buffer_)) : 0;
        position_ = 0;
        if (length_ <= 0) {
          length_ = 0;
          out[n] = 0;
          return any;
        }
      }
      const char c = buffer_[position_++];
      any = true;
      if (c == '\n') break;
      if (c != '\r' && n + 1 < size) out[n++] = c;
    }
    out[n] = 0;
    return true;
  }
};
// id \t flags \t codec \t name \t url
bool parse(char *line, uint8_t category, Station &out) {
  char *fields[5];
  int n = 0;
  fields[n++] = line;
  for (char *p = line; *p && n < 5; ++p)
    if (*p == '\t') {
      *p = 0;
      fields[n++] = p + 1;
    }
  if (n < 5) return false;
  out.id = uint16_t(strtoul(fields[0], nullptr, 10));
  out.flags = uint8_t(strtoul(fields[1], nullptr, 10));
  out.codec = uint8_t(strtoul(fields[2], nullptr, 10));
  out.category = category;
  strlcpy(out.name, fields[3], sizeof(out.name));
  strlcpy(out.url, fields[4], sizeof(out.url));
  return out.id && out.name[0] && out.url[0];
}
bool writeAll(int fd, const char *data, size_t length) {
  while (length) {
    const ssize_t n = ::write(fd, data, length);
    if (n <= 0) return false;
    data += n;
    length -= size_t(n);
  }
  return true;
}
bool writeStation(int fd, const Station &s) {
  char line[LINE + 16];
  const int n = snprintf(line, sizeof(line), "%u\t%u\t%u\t%s\t%s\n", unsigned(s.id), unsigned(s.flags),
                         unsigned(s.codec), s.name, s.url);
  return n > 0 && size_t(n) < sizeof(line) && writeAll(fd, line, size_t(n));
}
uint32_t freeBytes() {
  const uint32_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
  return total > used ? total - used : 0;
}
uint32_t fileSize(const char *path) {
  struct stat st;
  return ::stat(path, &st) == 0 ? uint32_t(st.st_size) : 0;
}
bool saveIndex() {
  DynamicJsonDocument doc(2048);
  doc["v"] = 1;
  doc["next"] = nextId;
  doc["volume"] = savedVolume;
  JsonArray last = doc.createNestedArray("last");
  last.add(lastPlayed.context);
  last.add(lastPlayed.category);
  last.add(lastPlayed.id);
  JsonArray list = doc.createNestedArray("cats");
  for (int i = 0; i < catCount; ++i) {
    JsonArray row = list.createNestedArray();
    row.add(cats[i].id);
    row.add(cats[i].name);
  }
  String text;
  serializeJson(doc, text);
  const int fd = ::open(REWRITE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return false;
  const bool ok = writeAll(fd, text.c_str(), text.length());
  ::close(fd);
  return ok && ::rename(REWRITE, INDEX) == 0;
}
// Counts the lines (stations) and starred ones of a category file.
void recount(Category &c) {
  char path[48], line[LINE];
  pathOf(c.id, path, sizeof(path));
  Reader reader(path);
  int n = 0, favorites = 0;
  Station s;
  while (reader.ok() && reader.line(line, sizeof(line)))
    if (parse(line, c.id, s)) {
      ++n;
      if (s.flags & FAVORITE) ++favorites;
    }
  c.count = uint8_t(min(n, 255));
  c.favorites = uint8_t(min(favorites, 255));
}
// Copies a category file through emit, which gets each station and the writer; it returns
// false to stop with an error. done() runs after the last station (to append one).
bool rewrite(uint8_t category, const std::function<bool(Station &, int fd)> &emit,
             const std::function<bool(int fd)> &done, String &error) {
  char path[48], line[LINE];
  pathOf(category, path, sizeof(path));
  if (freeBytes() < fileSize(path) + SPARE) { error = "Storage full"; return false; }
  const int fd = ::open(REWRITE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) { error = "Save failed"; return false; }
  bool ok = true;
  {
    Reader reader(path);
    Station s;
    while (ok && reader.ok() && reader.line(line, sizeof(line)))
      if (parse(line, category, s)) ok = emit(s, fd);
  }
  if (ok && done) ok = done(fd);
  ::close(fd);
  if (!ok) {
    ::unlink(REWRITE);
    if (error.isEmpty()) error = "Save failed";
    return false;
  }
  if (::rename(REWRITE, path) != 0) { error = "Save failed"; return false; }
  if (Category *c = catById(category)) recount(*c);
  return true;
}
void sanitize(char *text) {
  for (char *p = text; *p; ++p)
    if (*p == '\t' || *p == '\r' || *p == '\n') *p = ' ';
  // trim
  char *start = text;
  while (*start == ' ') ++start;
  if (start != text) memmove(text, start, strlen(start) + 1);
  for (size_t n = strlen(text); n && text[n - 1] == ' '; --n) text[n - 1] = 0;
}
bool cleanName(const char *in, char *out, String &error) {
  if (strlen(in) >= NAME_BYTES) { error = "Name too long"; return false; }
  strlcpy(out, in, NAME_BYTES);
  sanitize(out);
  if (!*out) { error = "Name required"; return false; }
  return true;
}
// Fills a new category file with one group of presets (first run, or a store that could not be read).
void writePresets(uint8_t category, uint8_t group) {
  char path[48];
  pathOf(category, path, sizeof(path));
  const int fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return;
  for (const Preset &p : PRESETS) {
    if (p.group != group) continue;
    Station s;
    s.id = nextId++;
    s.codec = p.codec;
    strlcpy(s.name, p.name, sizeof(s.name));
    strlcpy(s.url, p.url, sizeof(s.url));
    writeStation(fd, s);
  }
  ::close(fd);
}
// The full firmware's /radio.json: {"volume":n,"last":i,"stations":[{"name","url","codec"}]}.
bool migrateLegacy(uint8_t category) {
  if (!LittleFS.exists(LEGACY)) return false;
  File file = LittleFS.open(LEGACY, "r");
  if (!file) return false;
  DynamicJsonDocument doc(8192);
  const bool parsed = !deserializeJson(doc, file);
  file.close();
  if (!parsed) return false;
  char path[48];
  pathOf(category, path, sizeof(path));
  const int fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return false;
  int n = 0;
  const int lastIndex = doc["last"] | 0;
  for (JsonObjectConst row : doc["stations"].as<JsonArrayConst>()) {
    Station s;
    String error;
    strlcpy(s.name, row["name"] | "", sizeof(s.name));
    strlcpy(s.url, row["url"] | "", sizeof(s.url));
    const char *codec = row["codec"] | "auto";
    s.codec = !strcmp(codec, "mp3") ? 1 : !strcmp(codec, "aac") ? 2 : 0;
    if (!cleanStation(s, error) || n >= MAX_PER_CATEGORY) continue;
    s.id = nextId++;
    if (n == lastIndex) lastPlayed = {category, category, s.id};
    writeStation(fd, s);
    ++n;
  }
  ::close(fd);
  savedVolume = constrain(int(doc["volume"] | 60), 0, 100);
  return n > 0;
}
bool loadIndex() {
  char text[1536];  // 8 categories of 39-byte names fit with room to spare
  const int fd = ::open(INDEX, O_RDONLY);
  if (fd < 0) return false;
  size_t n = 0;
  for (ssize_t got; n + 1 < sizeof(text) && (got = ::read(fd, text + n, sizeof(text) - 1 - n)) > 0;) n += size_t(got);
  ::close(fd);
  text[n] = 0;
  DynamicJsonDocument doc(2048);
  if (deserializeJson(doc, text)) return false;
  nextId = max(1, int(doc["next"] | 1));
  savedVolume = constrain(int(doc["volume"] | 60), 0, 100);
  JsonArrayConst last = doc["last"];
  lastPlayed = {uint8_t(last[0] | 0), uint8_t(last[1] | 0), uint16_t(last[2] | 0)};
  catCount = 0;
  for (JsonArrayConst row : doc["cats"].as<JsonArrayConst>()) {
    if (catCount >= MAX_CATEGORIES) break;
    const uint8_t id = uint8_t(row[0] | 0);
    if (!id || catById(id)) continue;  // broken or duplicate entry
    Category &c = cats[catCount++];
    c = Category();
    c.id = id;
    strlcpy(c.name, row[1] | "", sizeof(c.name));
  }
  return catCount > 0;
}
uint8_t unusedId() {
  for (int id = 1; id < 250; ++id)
    if (!catById(uint8_t(id))) return uint8_t(id);
  return 0;
}
}  // namespace

bool cleanStation(Station &s, String &error) {
  char name[NAME_BYTES];
  if (!cleanName(s.name, name, error)) return false;
  strlcpy(s.name, name, sizeof(s.name));
  sanitize(s.url);
  for (const char *p = s.url; *p; ++p)
    if (*p == ' ') { error = "Invalid stream URL"; return false; }
  const bool secure = !strncmp(s.url, "https://", 8);
  if ((!secure && strncmp(s.url, "http://", 7)) || strlen(s.url) < (secure ? 13u : 12u)) {
    error = "Invalid stream URL";
    return false;
  }
  if (s.codec > 2) s.codec = 0;
  return true;
}

void factoryReset() {
  Lock lock;
  if (!mounted) return;
  char path[48];
  for (int i = 0; i < catCount; ++i) {
    pathOf(cats[i].id, path, sizeof(path));
    ::unlink(path);
  }
  ::unlink(INDEX);
  LittleFS.remove(LEGACY);  // the next start writes the presets
  catCount = 0;
}
bool begin(const char *defaultName, const char *englishName, const char *chineseName) {
  if (!mutex) mutex = xSemaphoreCreateRecursiveMutex();
  Lock lock;
  mounted = LittleFS.begin(true);
  if (!mounted) return false;
  ::mkdir(ROOT, 0755);
  ::unlink(REWRITE);
  ::unlink(IMPORT);
  if (!loadIndex()) {
    catCount = 1;
    cats[0] = Category();
    cats[0].id = 1;
    strlcpy(cats[0].name, defaultName && *defaultName ? defaultName : "Radio", sizeof(cats[0].name));
    nextId = 1;
    lastPlayed = Last();
    if (!migrateLegacy(1)) {  // no older list to keep: the preset categories
      strlcpy(cats[0].name, englishName && *englishName ? englishName : "English", sizeof(cats[0].name));
      writePresets(1, 0);
      catCount = 2;
      cats[1] = Category();
      cats[1].id = 2;
      strlcpy(cats[1].name, chineseName && *chineseName ? chineseName : "Chinese", sizeof(cats[1].name));
      writePresets(2, 1);
    }
    saveIndex();
  }
  for (int i = 0; i < catCount; ++i) recount(cats[i]);
  logOut.printf("RADIO_STORE categories=%d next=%u used=%u total=%u\n", catCount, unsigned(nextId),
                unsigned(LittleFS.usedBytes()), unsigned(LittleFS.totalBytes()));
  return true;
}
bool ready() { return mounted; }
int categories(Category *out) {
  Lock lock;
  for (int i = 0; i < catCount; ++i) out[i] = cats[i];
  return catCount;
}
bool categoryInfo(uint8_t id, Category &out) {
  Lock lock;
  const Category *c = catById(id);
  if (!c) return false;
  out = *c;
  return true;
}
int count(uint8_t list) {
  Lock lock;
  if (list != FAVORITES) {
    const Category *c = catById(list);
    return c ? c->count : 0;
  }
  int n = 0;
  for (int i = 0; i < catCount; ++i) n += cats[i].favorites;
  return n;
}
void each(uint8_t list, Visit visit, void *context) {
  Lock lock;
  char path[48], line[LINE];
  Station s;
  int position = 0;
  for (int i = 0; i < catCount; ++i) {
    if (list != FAVORITES && cats[i].id != list) continue;
    pathOf(cats[i].id, path, sizeof(path));
    Reader reader(path);
    while (reader.ok() && reader.line(line, sizeof(line))) {
      if (!parse(line, cats[i].id, s)) continue;
      if (list == FAVORITES && !(s.flags & FAVORITE)) continue;
      if (!visit(s, position++, context)) return;
    }
  }
}
bool at(uint8_t list, int position, Station &out) {
  struct Find { int position; Station *out; bool found; } find{position, &out, false};
  each(list, [](const Station &s, int p, void *c) {
    auto *f = static_cast<Find *>(c);
    if (p != f->position) return true;
    *f->out = s;
    f->found = true;
    return false;
  }, &find);
  return find.found;
}
bool find(uint8_t category, uint16_t id, Station &out) {
  struct Find { uint16_t id; Station *out; bool found; } search{id, &out, false};
  each(category, [](const Station &s, int, void *c) {
    auto *f = static_cast<Find *>(c);
    if (s.id != f->id) return true;
    *f->out = s;
    f->found = true;
    return false;
  }, &search);
  return search.found;
}
int positionOf(uint8_t list, uint8_t category, uint16_t id) {
  struct Find { uint8_t category; uint16_t id; int position; } search{category, id, -1};
  each(list, [](const Station &s, int p, void *c) {
    auto *f = static_cast<Find *>(c);
    if (s.id != f->id || s.category != f->category) return true;
    f->position = p;
    return false;
  }, &search);
  return search.position;
}

bool addCategory(const char *name, uint8_t &id, String &error) {
  Lock lock;
  if (catCount >= MAX_CATEGORIES) { error = "Too many categories"; return false; }
  Category c;
  if (!cleanName(name, c.name, error)) return false;
  c.id = unusedId();
  if (!c.id) { error = "Too many categories"; return false; }
  if (freeBytes() < SPARE) { error = "Storage full"; return false; }
  char path[48];
  pathOf(c.id, path, sizeof(path));
  const int fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) { error = "Save failed"; return false; }
  ::close(fd);
  cats[catCount++] = c;
  if (!saveIndex()) { --catCount; ::unlink(path); error = "Save failed"; return false; }
  id = c.id;
  return true;
}
bool renameCategory(uint8_t id, const char *name, String &error) {
  Lock lock;
  Category *c = catById(id);
  if (!c) { error = "Category not found"; return false; }
  char clean[NAME_BYTES];
  if (!cleanName(name, clean, error)) return false;
  char old[NAME_BYTES];
  strlcpy(old, c->name, sizeof(old));
  strlcpy(c->name, clean, sizeof(c->name));
  if (!saveIndex()) { strlcpy(c->name, old, sizeof(c->name)); error = "Save failed"; return false; }
  return true;
}
bool deleteCategory(uint8_t id, String &error) {
  Lock lock;
  const int i = catIndex(id);
  if (i < 0) { error = "Category not found"; return false; }
  if (catCount <= 1) { error = "Keep one category"; return false; }
  const Category removed = cats[i];
  for (int k = i; k + 1 < catCount; ++k) cats[k] = cats[k + 1];
  --catCount;
  if (!saveIndex()) {
    for (int k = catCount; k > i; --k) cats[k] = cats[k - 1];
    cats[i] = removed;
    ++catCount;
    error = "Save failed";
    return false;
  }
  char path[48];
  pathOf(id, path, sizeof(path));
  ::unlink(path);
  return true;
}
bool moveCategory(uint8_t id, int to, String &error) {
  Lock lock;
  const int from = catIndex(id);
  if (from < 0) { error = "Category not found"; return false; }
  to = constrain(to, 0, catCount - 1);
  if (to == from) return true;
  const Category moved = cats[from];
  if (to > from) for (int k = from; k < to; ++k) cats[k] = cats[k + 1];
  else for (int k = from; k > to; --k) cats[k] = cats[k - 1];
  cats[to] = moved;
  if (!saveIndex()) { error = "Save failed"; return false; }
  return true;
}
bool saveStation(Station &station, uint8_t to, String &error) {
  Lock lock;
  if (!cleanStation(station, error)) return false;
  Category *target = catById(to);
  if (!target) { error = "Category not found"; return false; }
  const bool moving = station.id && station.category != to;
  if ((!station.id || moving) && target->count >= MAX_PER_CATEGORY) { error = "Category full"; return false; }
  if (station.id && !moving) {  // edit in place
    bool found = false;
    const bool ok = rewrite(to, [&](Station &s, int fd) {
      if (s.id == station.id) {
        found = true;
        s.codec = station.codec;
        s.flags = station.flags;
        strlcpy(s.name, station.name, sizeof(s.name));
        strlcpy(s.url, station.url, sizeof(s.url));
      }
      return writeStation(fd, s);
    }, nullptr, error);
    if (ok && !found) { error = "Station not found"; return false; }
    return ok;
  }
  if (moving) {  // out of the old category first, then appended to the new one
    bool found = false;
    if (!rewrite(station.category, [&](Station &s, int fd) {
          if (s.id != station.id) return writeStation(fd, s);
          found = true;
          return true;
        }, nullptr, error)) return false;
    if (!found) { error = "Station not found"; return false; }
  } else {
    if (nextId >= 65000) { error = "Too many stations"; return false; }
    station.id = nextId++;
  }
  if (freeBytes() < SPARE) { error = "Storage full"; return false; }
  char path[48];
  pathOf(to, path, sizeof(path));
  const int fd = ::open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd < 0) { error = "Save failed"; return false; }
  station.category = to;
  const bool ok = writeStation(fd, station);
  ::close(fd);
  if (!ok) { error = "Save failed"; return false; }
  ++target->count;
  if (station.flags & FAVORITE) ++target->favorites;
  if (!moving) saveIndex();  // keeps the next id
  return true;
}
bool deleteStation(uint8_t category, uint16_t id, String &error) {
  Lock lock;
  if (!catById(category)) { error = "Category not found"; return false; }
  bool found = false;
  const bool ok = rewrite(category, [&](Station &s, int fd) {
    if (s.id != id) return writeStation(fd, s);
    found = true;
    return true;
  }, nullptr, error);
  if (ok && !found) { error = "Station not found"; return false; }
  return ok;
}
bool moveStation(uint8_t category, uint16_t id, int to, String &error) {
  Lock lock;
  Station moved;
  if (!find(category, id, moved)) { error = "Station not found"; return false; }
  int position = 0;
  bool placed = false;
  return rewrite(category, [&](Station &s, int fd) {
    if (s.id == id) return true;  // written at its new place
    if (!placed && position == to) {
      placed = true;
      if (!writeStation(fd, moved)) return false;
    }
    ++position;
    return writeStation(fd, s);
  }, [&](int fd) { return placed || writeStation(fd, moved); }, error);
}
bool setFavorite(uint8_t category, uint16_t id, bool on, String &error) {
  Lock lock;
  if (!catById(category)) { error = "Category not found"; return false; }
  bool found = false;
  const bool ok = rewrite(category, [&](Station &s, int fd) {
    if (s.id == id) {
      found = true;
      s.flags = on ? (s.flags | FAVORITE) : (s.flags & ~FAVORITE);
    }
    return writeStation(fd, s);
  }, nullptr, error);
  if (ok && !found) { error = "Station not found"; return false; }
  return ok;
}
bool importBegin(uint8_t category, String &error) {
  Lock lock;
  importAbort();
  if (!catById(category)) { error = "Category not found"; return false; }
  if (freeBytes() < 2 * SPARE) { error = "Storage full"; return false; }
  importFd = ::open(IMPORT, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (importFd < 0) { error = "Save failed"; return false; }
  importCategory = category;
  importCount = 0;
  importFirstId = nextId;
  return true;
}
bool importAdd(Station station, String &error) {
  Lock lock;
  if (importFd < 0) { error = "Import not started"; return false; }
  if (!cleanStation(station, error)) return false;
  if (importCount >= MAX_PER_CATEGORY) { error = "Category full"; return false; }
  if (freeBytes() < SPARE) { error = "Storage full"; return false; }
  if (nextId >= 65000) { error = "Too many stations"; return false; }
  station.id = nextId++;
  station.flags &= FAVORITE;
  if (!writeStation(importFd, station)) { error = "Save failed"; return false; }
  ++importCount;
  return true;
}
bool importCommit(String &error) {
  Lock lock;
  if (importFd < 0) { error = "Import not started"; return false; }
  ::close(importFd);
  importFd = -1;
  Category *c = catById(importCategory);
  char path[48];
  pathOf(importCategory, path, sizeof(path));
  if (!c || ::rename(IMPORT, path) != 0) {
    ::unlink(IMPORT);
    nextId = importFirstId;
    error = "Save failed";
    return false;
  }
  recount(*c);
  saveIndex();
  return true;
}
void importAbort() {
  Lock lock;
  if (importFd < 0) return;
  ::close(importFd);
  importFd = -1;
  ::unlink(IMPORT);
  nextId = importFirstId;
}
int volume() { return savedVolume; }
void setVolume(int value) {
  Lock lock;
  value = constrain(value, 0, 100);
  if (value == savedVolume) return;
  savedVolume = value;
  saveIndex();
}
Last last() {
  Lock lock;
  return lastPlayed;
}
void setLast(const Last &value) {
  Lock lock;
  if (value.context == lastPlayed.context && value.category == lastPlayed.category && value.id == lastPlayed.id) return;
  lastPlayed = value;
  saveIndex();
}
void usage(uint32_t &used, uint32_t &total) {
  Lock lock;
  used = mounted ? LittleFS.usedBytes() : 0;
  total = mounted ? LittleFS.totalBytes() : 0;
}
}  // namespace store
}  // namespace radio
