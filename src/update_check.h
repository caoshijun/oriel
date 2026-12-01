#pragma once
// Firmware update check. Oriel is updated over USB only (the web installer): the 4 MB flash
// has no room for a second image, so there is no OTA. The device only finds out that a newer
// release exists and says so (red dot on the menu gear, About > new version with the
// installer's QR code, a banner in the web page).
//
// Once a week (and on "Check now" in the web page) a task on core 0 asks the update Worker
//   https://oriel-update.caoshijun.workers.dev/check?v=<version>&b=<firmware>&id=<anonymous id>
// which answers with latest.json from the site (tools/update-worker) and counts the device;
// if the Worker does not answer, latest.json is read from GitHub Pages directly. The id is
// the first 8 bytes of SHA-256(MAC + "oriel-update"): the same each week, not the MAC.
// Settings in NVS "cyd": updOn (checks on, default true), updAt (last answer, UTC seconds),
// updVer (newest version seen). Nothing is sent while the checks are off.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <esp_mac.h>
#include <mbedtls/sha256.h>
#include "cert_bundle.h"
#include "serial_log.h"

namespace updateCheck {
constexpr const char *WORKER = "https://oriel-update.caoshijun.workers.dev/check";
constexpr const char *PAGES = "https://caoshijun.github.io/oriel/install/latest.json";
constexpr const char *INSTALLER = "https://caoshijun.github.io/oriel/install/";
constexpr uint32_t WEEK = 7UL * 86400UL, RETRY_MS = 6UL * 3600UL * 1000UL, AFTER_CONNECT_MS = 60000;

struct Answer {
  bool ok = false;
  char version[16] = "", date[16] = "", notes[240] = "", error[48] = "";
};
static bool enabled = true;
static uint32_t checkedAt = 0;          // UTC seconds of the last answer
static char latest[16] = "";            // newest version seen (kept in NVS)
static char date[16] = "", notes[240] = "", lastError[48] = "";  // this session only
static volatile bool running = false, done = false;
static Answer answer;
static char request[200] = "", language[8] = "en";
static uint32_t failedAt = 0, connectedAt = 0;
static bool wasConnected = false;

// "v3.3.12" -> 3, 3, 12 (missing parts are 0).
inline bool newer(const char *candidate, const char *current) {
  int a[3] = {}, b[3] = {};
  sscanf(candidate[0] == 'v' ? candidate + 1 : candidate, "%d.%d.%d", &a[0], &a[1], &a[2]);
  sscanf(current[0] == 'v' ? current + 1 : current, "%d.%d.%d", &b[0], &b[1], &b[2]);
  for (int i = 0; i < 3; ++i)
    if (a[i] != b[i]) return a[i] > b[i];
  return false;
}
static const char *current = "";
inline bool available() { return latest[0] && newer(latest, current); }

inline void begin(Preferences &prefs, const char *firmwareVersion) {
  current = firmwareVersion;
  enabled = prefs.getBool("updOn", true);
  checkedAt = prefs.getUInt("updAt", 0);
  strlcpy(latest, prefs.getString("updVer", "").c_str(), sizeof(latest));
}
inline void setEnabled(Preferences &prefs, bool on) {
  enabled = on;
  prefs.putBool("updOn", on);
}
inline String deviceId() {
  uint8_t mac[6] = {}, hash[32];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts_ret(&ctx, 0);
  mbedtls_sha256_update_ret(&ctx, mac, sizeof(mac));
  mbedtls_sha256_update_ret(&ctx, reinterpret_cast<const uint8_t *>("oriel-update"), 12);
  mbedtls_sha256_finish_ret(&ctx, hash);
  mbedtls_sha256_free(&ctx);
  char id[17];
  for (int i = 0; i < 8; ++i) snprintf(id + i * 2, 3, "%02x", hash[i]);
  return id;
}

inline bool fetch(const char *url, Answer &out) {
  WiFiClientSecure *tls = new (std::nothrow) WiFiClientSecure;
  if (!tls) { strlcpy(out.error, "no memory", sizeof(out.error)); return false; }
  tls->setCACertBundle(certBundle);
  tls->setHandshakeTimeout(12);
  bool ok = false;
  {
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(8000);
    http.setUserAgent(String("Oriel/") + current);
    if (http.begin(*tls, url)) {
      const int status = http.GET();
      if (status == 200) {
        StaticJsonDocument<128> filter;
        filter["version"] = true;
        filter["date"] = true;
        filter["notes"][language] = true;
        DynamicJsonDocument doc(1024);
        if (!deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter)) && doc["version"].is<const char *>()) {
          strlcpy(out.version, doc["version"], sizeof(out.version));
          strlcpy(out.date, doc["date"] | "", sizeof(out.date));
          strlcpy(out.notes, doc["notes"][language] | "", sizeof(out.notes));
          ok = out.version[0] == 'v';
        } else strlcpy(out.error, "bad answer", sizeof(out.error));
      } else snprintf(out.error, sizeof(out.error), status > 0 ? "HTTP %d" : "connection failed (%d)", status);
      http.end();
    } else strlcpy(out.error, "bad address", sizeof(out.error));
  }
  delete tls;
  return ok;
}
static void task(void *) {
  Answer a;
  a.ok = fetch(request, a);
  if (!a.ok) {
    char first[48];
    strlcpy(first, a.error, sizeof(first));
    a = Answer();
    a.ok = fetch(PAGES, a);
    if (!a.ok) snprintf(a.error, sizeof(a.error), "%s; pages: %s", first, a.error);
  }
  logOut.printf("UPDATE_CHECK ok=%d latest=%s error=%s\n", a.ok, a.version, a.error);
  answer = a;
  done = true;
  running = false;
  vTaskDelete(nullptr);
}
// A check now (core 0, 10 KB stack). False when one runs or the memory for TLS is not there.
inline bool start(const char *board, const char *lang) {
  if (running) return false;
  if (heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 30000) { strlcpy(lastError, "not enough memory now", sizeof(lastError)); return false; }
  strlcpy(language, lang, sizeof(language));
  snprintf(request, sizeof(request), "%s?v=%s&b=%s&id=%s&l=%s", WORKER, current, board, deviceId().c_str(), language);
  running = true;
  done = false;
  if (xTaskCreatePinnedToCore(task, "update", 10240, nullptr, 1, nullptr, 0) != pdPASS) {
    running = false;
    return false;
  }
  return true;
}
// Main loop. connected / utc (0 until NTP has set the clock) / busy (audio playing, setup:
// no check then). True when an answer arrived (redraw: the gear's dot).
inline bool tick(Preferences &prefs, bool connected, uint32_t utc, bool busy, const char *board, const char *lang) {
  const uint32_t now = millis();
  if (connected && !wasConnected) connectedAt = now;
  wasConnected = connected;
  if (done) {
    done = false;
    if (answer.ok) {
      checkedAt = utc ? utc : checkedAt;
      prefs.putUInt("updAt", checkedAt);
      if (strcmp(latest, answer.version)) { strlcpy(latest, answer.version, sizeof(latest)); prefs.putString("updVer", latest); }
      strlcpy(date, answer.date, sizeof(date));
      strlcpy(notes, answer.notes, sizeof(notes));
      lastError[0] = 0;
      failedAt = 0;
    } else {
      strlcpy(lastError, answer.error, sizeof(lastError));
      failedAt = now ? now : 1;
    }
    return true;
  }
  if (!enabled || running || !connected || busy || !utc || uint32_t(now - connectedAt) < AFTER_CONNECT_MS) return false;
  if (checkedAt && utc >= checkedAt && utc - checkedAt < WEEK) return false;
  if (failedAt && uint32_t(now - failedAt) < RETRY_MS) return false;
  if (!start(board, lang)) failedAt = now ? now : 1;
  return false;
}
inline void write(JsonObject out) {
  out["enabled"] = enabled;
  out["current"] = current;
  out["latest"] = latest;
  out["available"] = available();
  out["checkedAt"] = checkedAt;
  out["checking"] = bool(running);
  out["date"] = date;
  out["notes"] = notes;
  out["error"] = lastError;
  out["installer"] = INSTALLER;
  out["changelog"] = String(INSTALLER) + "CHANGELOG.md";
}
}  // namespace updateCheck
