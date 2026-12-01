#pragma once
#include "serial_log.h"
// The clock's time zone and the weather city from the public IP address.
//
// A new (or reset) device starts with one UTC clock and one placeholder weather city
// (geo_defaults.h, DisplaySettings::autoLocate). Once Wi-Fi is up, a short task asks
//   1. http://ip-api.com/json (free, non-commercial, plain HTTP: no TLS memory), then
//   2. https://ipwho.is (free, HTTPS) if the first does not answer,
// and main.cpp puts the answer in place: one clock in that zone, one weather city. Failures
// are retried (1 min, then every 10 min) for as long as the placeholders are untouched; the
// web page's "Use my location" asks again on demand and replaces the first clock and city.
// IP location is city-level at best (a VPN or the operator's gateway can be elsewhere).
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include "cert_bundle.h"
#include "geo_defaults.h"

namespace geoLocate {
struct Result {
  bool ok = false;
  char zone[48] = "";   // IANA id
  char city[64] = "";
  double latitude = 0, longitude = 0;
  bool haveOffset = false;
  int offsetMinutes = 0;  // current UTC offset, for zones the catalogue lacks
  const char *source = "";
};
static volatile bool busy = false, done = false;
static Result result;
static bool manual = false;  // the web page asked: replace the first clock and city
static char language[8] = "en";
static uint32_t nextTry = 0, failures = 0;

inline bool fetch(const char *url, bool secure, JsonDocument &doc, const JsonDocument &filter) {
  WiFiClient plain;
  WiFiClientSecure *tls = nullptr;
  if (secure) {
    tls = new (std::nothrow) WiFiClientSecure;
    if (!tls) return false;
    tls->setCACertBundle(certBundle);
    tls->setHandshakeTimeout(12);
  }
  bool ok = false;
  {
    HTTPClient http;
    http.setConnectTimeout(6000);
    http.setTimeout(8000);
    http.setUserAgent("Oriel");
    if (http.begin(secure ? static_cast<WiFiClient &>(*tls) : plain, url)) {
      const int status = http.GET();
      if (status == 200)
        ok = !deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
      else
        logOut.printf("GEO_HTTP url=%s status=%d\n", url, status);
      http.end();
    }
  }
  delete tls;
  return ok;
}
inline void copyText(char *out, size_t size, const char *in) { strlcpy(out, in ? in : "", size); }

static void task(void *) {
  Result r;
  {
    // ip-api: city names in the page language where it has them.
    const char *lang = !strcmp(language, "zh") ? "zh-CN" : !strcmp(language, "de") ? "de"
                     : !strcmp(language, "fr") ? "fr" : !strcmp(language, "ja") ? "ja"
                     : !strcmp(language, "es") ? "es" : "en";
    char url[128];
    snprintf(url, sizeof(url), "http://ip-api.com/json/?fields=status,city,lat,lon,timezone,offset&lang=%s", lang);
    StaticJsonDocument<96> filter;
    for (const char *k : {"status", "city", "lat", "lon", "timezone", "offset"}) filter[k] = true;
    DynamicJsonDocument doc(512);
    if (fetch(url, false, doc, filter) && !strcmp(doc["status"] | "", "success") && doc["timezone"].is<const char *>()) {
      r.ok = true;
      copyText(r.zone, sizeof(r.zone), doc["timezone"]);
      copyText(r.city, sizeof(r.city), doc["city"]);
      r.latitude = doc["lat"] | 0.0;
      r.longitude = doc["lon"] | 0.0;
      r.haveOffset = doc["offset"].is<int>();
      r.offsetMinutes = (doc["offset"] | 0) / 60;
      r.source = "ip-api";
    }
  }
  if (!r.ok) {
    StaticJsonDocument<160> filter;
    for (const char *k : {"success", "city", "latitude", "longitude"}) filter[k] = true;
    filter["timezone"]["id"] = true;
    filter["timezone"]["offset"] = true;
    DynamicJsonDocument doc(512);
    if (fetch("https://ipwho.is/", true, doc, filter) && (doc["success"] | false) &&
        doc["timezone"]["id"].is<const char *>()) {
      r.ok = true;
      copyText(r.zone, sizeof(r.zone), doc["timezone"]["id"]);
      copyText(r.city, sizeof(r.city), doc["city"]);
      r.latitude = doc["latitude"] | 0.0;
      r.longitude = doc["longitude"] | 0.0;
      r.haveOffset = doc["timezone"]["offset"].is<int>();
      r.offsetMinutes = (doc["timezone"]["offset"] | 0) / 60;
      r.source = "ipwho.is";
    }
  }
  logOut.printf("GEO_LOCATE ok=%d source=%s zone=%s city=%s lat=%.4f lon=%.4f\n", r.ok, r.source, r.zone, r.city,
                r.latitude, r.longitude);
  result = r;
  done = true;
  busy = false;
  vTaskDelete(nullptr);
}
// Starts a lookup (core 0; 10 KB stack for the HTTPS fallback). False if one is running.
inline bool start(const char *lang, bool replaceFirst) {
  if (busy) return false;
  strlcpy(language, lang, sizeof(language));
  manual = replaceFirst;
  busy = true;
  done = false;
  if (xTaskCreatePinnedToCore(task, "geo", 10240, nullptr, 1, nullptr, 0) != pdPASS) {
    busy = false;
    return false;
  }
  return true;
}
}  // namespace geoLocate
