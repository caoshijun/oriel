#pragma once
// Saved radio stations, kept in LittleFS in up to 8 categories of up to 100 stations each.
// RAM holds only the index (category names and counts); each category is one text file with
// one station per line, read and rewritten line by line, so a category never sits in RAM.
//   /rc/index.json  {"v":1,"next":N,"volume":60,"last":[context,category,id],"cats":[[id,"name"],...]}
//   /rc/<id>.txt    id \t flags \t codec \t name \t url \n
// The full Oriel firmware keeps its own list in /radio.json; it is read once to fill the
// first category and never changed, so flashing that firmware again finds its list intact.
#include <Arduino.h>

namespace radio {
namespace store {
constexpr int MAX_CATEGORIES = 8, MAX_PER_CATEGORY = 100, NAME_BYTES = 40, URL_BYTES = 256;
constexpr uint8_t FAVORITES = 0;  // a virtual category: the starred stations of every category
enum : uint8_t { FAVORITE = 1 };  // Station::flags
struct Station {
  uint16_t id = 0;
  uint8_t category = 0, flags = 0, codec = 0;  // codec: radio::Codec
  char name[NAME_BYTES] = "";
  char url[URL_BYTES] = "";
};
struct Category {
  uint8_t id = 0, count = 0, favorites = 0;
  char name[NAME_BYTES] = "";
};
// The list a station was played from (a category or FAVORITES) and the station.
struct Last {
  uint8_t context = 0, category = 0;
  uint16_t id = 0;
  Last() {}  // C++11 (the ESP32 toolchain): default member values stop brace initialization
  Last(uint8_t context, uint8_t category, uint16_t id) : context(context), category(category), id(id) {}
};

// Mounts LittleFS and loads the index, creating it on the first run (from /radio.json, or
// the presets) in a category named defaultName.
bool begin(const char *defaultName, const char *englishName, const char *chineseName);
bool ready();
// Deletes every category, station and the legacy /radio.json; the next begin() writes the
// presets. For the device's factory reset (it restarts right after).
void factoryReset();
int categories(Category *out);  // the index in order; returns how many (<= MAX_CATEGORIES)
bool categoryInfo(uint8_t id, Category &out);
int count(uint8_t category);    // FAVORITES: starred stations of all categories
// Calls visit for each station of a list in order (FAVORITES: category by category) until it
// returns false. The store stays locked meanwhile: visit must not call back into it.
using Visit = bool (*)(const Station &station, int position, void *context);
void each(uint8_t list, Visit visit, void *context);
bool at(uint8_t list, int position, Station &out);
bool find(uint8_t category, uint16_t id, Station &out);
int positionOf(uint8_t list, uint8_t category, uint16_t id);  // -1 when not in that list

// Edits; false with an English error for the web page.
bool addCategory(const char *name, uint8_t &id, String &error);
bool renameCategory(uint8_t id, const char *name, String &error);
bool deleteCategory(uint8_t id, String &error);
bool moveCategory(uint8_t id, int toIndex, String &error);
// station.id 0 adds a station to toCategory; otherwise station.category is where it is now
// and toCategory where it goes (the same one to edit in place). Sets station.id when new.
bool saveStation(Station &station, uint8_t toCategory, String &error);
bool deleteStation(uint8_t category, uint16_t id, String &error);
bool moveStation(uint8_t category, uint16_t id, int toPosition, String &error);
bool setFavorite(uint8_t category, uint16_t id, bool on, String &error);
// Replaces a category's stations: begin, add each, commit (or abort).
bool importBegin(uint8_t category, String &error);
bool importAdd(Station station, String &error);
bool importCommit(String &error);
void importAbort();

int volume();
void setVolume(int value);  // written with the index
Last last();
void setLast(const Last &value);
void usage(uint32_t &used, uint32_t &total);  // LittleFS bytes
// Cleans names and URLs (tabs, line breaks, surrounding spaces) and checks them.
bool cleanStation(Station &station, String &error);
}  // namespace store
}  // namespace radio
