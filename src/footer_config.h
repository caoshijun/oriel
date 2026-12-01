#pragma once
#include <ArduinoJson.h>

namespace footerConfig {
// Each item stores its position: hidden, top-left, top-right, bottom-left, bottom-right.
struct Layout {
  uint8_t order[7]={0,1,2,3,4,5,6};
  uint8_t position[7]={1,1,1,1,1,2,2};
  // Page buttons: left third previous, middle menu, right third next (arrows at both ends).
  bool nav=true;
};
struct Settings {
  Layout landscape, portrait;
  Settings() {
    const uint8_t positions[]={3,3,3,1,1,2,4};
    memcpy(portrait.position,positions,sizeof(positions));
  }
};
inline bool readLayout(JsonArrayConst rows, Layout &out, bool portrait) {
  if (rows.size()!=7) return false;
  unsigned seen=0;
  for (int i=0;i<7;++i) {
    auto row=rows[i].as<JsonArrayConst>();
    if (row.size()!=2 || !row[0].is<int>() || !row[1].is<int>()) return false;
    int id=row[0], position=row[1];
    if (id<0 || id>=7 || position<0 || position>(portrait?4:2) || (seen&(1u<<id))) return false;
    seen|=1u<<id;
    out.order[i]=id;
    out.position[id]=position;
  }
  return true;
}
inline bool read(JsonObjectConst object,Settings &settings) {
  Settings next;
  if (!readLayout(object["landscape"],next.landscape,false) ||
      !readLayout(object["portrait"],next.portrait,true)) return false;
  // Older layouts (and backups) have no switches: the page buttons stay on.
  for (const char *key : {"landscapeNav","portraitNav"}) {
    JsonVariantConst value=object[key];
    if (!value.isNull() && !value.is<bool>()) return false;
  }
  next.landscape.nav=object["landscapeNav"]|true;
  next.portrait.nav=object["portraitNav"]|true;
  settings=next;
  return true;
}
inline void write(JsonObject object,const Settings &settings) {
  for (bool portrait : {false,true}) {
    const auto &layout=portrait?settings.portrait:settings.landscape;
    auto rows=object.createNestedArray(portrait?"portrait":"landscape");
    for (int id : layout.order) {
      auto row=rows.createNestedArray();
      row.add(id);
      row.add(layout.position[id]);
    }
    object[portrait?"portraitNav":"landscapeNav"]=layout.nav;
  }
}
}
