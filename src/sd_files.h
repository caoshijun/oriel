#pragma once
#include "serial_log.h"
// Web file manager for the SD card: list, download, upload, delete, rename, make folders.
//   GET  /api/files?path=/mp3            {"path","entries":[{"n":name,"d":dir,"s":bytes,"t":unix}],"more"}
//   GET  /api/files/download?path=/a.txt  the file
//   POST /api/files/upload               raw body (application/octet-stream); headers
//        X-File-Path: the destination, percent-encoded UTF-8; X-Overwrite: 1 to replace
//   POST /api/files/delete  {"path"}       a file, or an empty folder
//   POST /api/files/rename  {"from","to"}  a file or folder; "to" must not exist
//   POST /api/files/mkdir   {"path"}
// Uploads are written to "<path>.part" and renamed when complete, so an interrupted upload
// never leaves a truncated file under the real name. Changes need the MFA admin session
// (when MFA is configured) and are refused while playback uses the card or the network.
// Header-only; included once by main.cpp (after trustedHost and mfaAdminAllowed).
#include <WebServer.h>
#include <ArduinoJson.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sd_card.h"
#include "settings_api.h"
#include "mfa.h"

bool trustedHost(WebServer &server);
bool mfaAdminAllowed();

namespace sdfiles {
constexpr const char *MOUNT = "/sd";
constexpr int LIST_LIMIT = 1000;
// Set by main.cpp: true while playback needs the card or the network (changes wait).
static bool (*busy)() = nullptr;
// Set by main.cpp: shown on the screen while an upload blocks the main loop.
static void (*progress)(const char *name, uint32_t done, uint32_t total, bool finished) = nullptr;

inline String full(const String &clean) { return clean == "/" ? String(MOUNT) : String(MOUNT) + clean; }
inline String baseName(const String &path) { return path.substring(path.lastIndexOf('/') + 1); }
inline String parentOf(const String &path) {
  const int slash = path.lastIndexOf('/');
  return slash <= 0 ? String("/") : path.substring(0, slash);
}
inline bool isDir(const String &clean) {
  struct stat st;
  return stat(full(clean).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
inline bool exists(const String &clean) {
  struct stat st;
  return stat(full(clean).c_str(), &st) == 0;
}
inline int hexValue(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}
inline String percentDecode(const String &in) {
  String out;
  out.reserve(in.length());
  for (size_t i = 0; i < in.length(); ++i) {
    const int hi = in[i] == '%' && i + 2 < in.length() ? hexValue(in[i + 1]) : -1;
    const int lo = hi >= 0 ? hexValue(in[i + 2]) : -1;
    if (in[i] == '%' && hi >= 0 && lo >= 0) { out += char(hi * 16 + lo); i += 2; }
    else out += in[i];
  }
  return out;
}
inline String percentEncode(const String &in) {
  static const char hex[] = "0123456789ABCDEF";
  String out;
  for (size_t i = 0; i < in.length(); ++i) {
    const unsigned char c = in[i];
    if (isalnum(c) || strchr("-_.~", c)) out += char(c);
    else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
  }
  return out;
}
inline const char *mimeOf(const String &name) {
  String n = name;
  n.toLowerCase();
  if (n.endsWith(".mp3")) return "audio/mpeg";
  if (n.endsWith(".txt")) return "text/plain; charset=utf-8";
  if (n.endsWith(".jpg") || n.endsWith(".jpeg")) return "image/jpeg";
  if (n.endsWith(".json")) return "application/json";
  return "application/octet-stream";
}
// Common checks of the changing routes; sends the error itself.
inline bool cardForChange(WebServer &web) {
  if (!mfaAdminAllowed()) return false;
  if (busy && busy()) { apiError(web, 409, "Stop playback first"); return false; }
  if (!sdcard::ready()) { apiError(web, 503, "No SD card"); return false; }
  return true;
}
inline bool pathArg(WebServer &web, const char *value, String &out) {
  if (!sdcard::cleanPath(value, out)) { apiError(web, 400, "Invalid path"); return false; }
  return true;
}

// The upload: a raw body streamed straight to the card.
class UploadHandler : public RequestHandler {
 public:
  bool canHandle(HTTPMethod method, String uri) override { return method == HTTP_POST && uri == "/api/files/upload"; }
  bool canRaw(String uri) override { return uri == "/api/files/upload"; }
  void raw(WebServer &web, String, HTTPRaw &raw) override {
    if (raw.status == RAW_START) { start(web); return; }
    if (raw.status == RAW_WRITE) {
      if (fd_ < 0 || !raw.currentSize) return;
      if (::write(fd_, raw.buf, raw.currentSize) != ssize_t(raw.currentSize)) {
        fail(507, "SD card full or removed");
        return;
      }
      written_ += raw.currentSize;
      const uint32_t now = millis();
      if (progress && uint32_t(now - shownAt_) >= 500) { shownAt_ = now; progress(name_.c_str(), written_, total_, false); }
      return;
    }
    if (raw.status == RAW_END) { finish(); return; }
    // RAW_ABORTED: the connection dropped.
    fail(400, "Upload interrupted");
  }
  bool handle(WebServer &web, HTTPMethod, String) override {
    if (code_) apiError(web, code_, error_);
    else {
      web.sendHeader("Cache-Control", "no-store");
      web.send(200, "application/json", String("{\"saved\":true,\"size\":") + written_ + "}");
    }
    return true;
  }

 private:
  int fd_ = -1, code_ = 0;
  String error_, path_, part_, name_;
  bool overwrite_ = false;
  uint32_t written_ = 0, total_ = 0, shownAt_ = 0;

  void reject(int code, const char *message) { code_ = code; error_ = message; }
  void start(WebServer &web) {
    if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
    code_ = 0; error_ = ""; written_ = 0; shownAt_ = 0;
    total_ = strtoul(web.header("Content-Length").c_str(), nullptr, 10);
    // The Host check of HostGuard runs only after the body: repeat it before writing anything.
    if (!trustedHost(web) || !controlOriginAllowed(web.header("Origin"), web.hostHeader())) return reject(403, "Host rejected");
    if (mfa::configured() && !mfa::authorized(web.header("X-MFA-Session"))) return reject(401, "Unlock MFA management first");
    if (busy && busy()) return reject(409, "Stop playback first");
    if (!sdcard::ready()) return reject(503, "No SD card");
    if (!sdcard::cleanPath(percentDecode(web.header("X-File-Path")).c_str(), path_) || path_ == "/") return reject(400, "Invalid path");
    overwrite_ = web.header("X-Overwrite") == "1";
    name_ = baseName(path_);
    sdcard::Lock lock;
    if (!isDir(parentOf(path_))) return reject(404, "Folder not found");
    if (isDir(path_)) return reject(409, "A folder has that name");
    if (exists(path_) && !overwrite_) return reject(409, "File exists");
    part_ = path_ + ".part";
    sdcard::borrow();
    fd_ = ::open(full(part_).c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd_ < 0) { sdcard::failed(); return reject(507, "Cannot write to the SD card"); }
    logOut.printf("SD_UPLOAD start path=%s bytes=%u\n", path_.c_str(), unsigned(total_));
    if (progress) progress(name_.c_str(), 0, total_, false);
  }
  void fail(int code, const char *message) {
    if (fd_ >= 0) {
      ::close(fd_);
      fd_ = -1;
      ::unlink(full(part_).c_str());
      logOut.printf("SD_UPLOAD failed path=%s after=%u: %s\n", path_.c_str(), unsigned(written_), message);
      if (progress) progress(name_.c_str(), written_, total_, true);
    }
    if (!code_) reject(code, message);
  }
  void finish() {
    if (fd_ < 0) return;  // rejected at the start: nothing was written
    if (::fsync(fd_) != 0 || ::close(fd_) != 0) { fd_ = -1; ::unlink(full(part_).c_str()); reject(507, "SD card full or removed"); return; }
    fd_ = -1;
    sdcard::Lock lock;
    if (overwrite_ && exists(path_)) ::unlink(full(path_).c_str());
    if (::rename(full(part_).c_str(), full(path_).c_str()) != 0) {
      ::unlink(full(part_).c_str());
      reject(500, "Save failed");
    }
    logOut.printf("SD_UPLOAD done path=%s bytes=%u\n", path_.c_str(), unsigned(written_));
    if (progress) progress(name_.c_str(), written_, total_, true);
  }
};

inline void routes(WebServer &web) {
  web.on("/api/files", HTTP_GET, [&web] {
    String path;
    if (!pathArg(web, web.arg("path").c_str(), path)) return;
    sdcard::Lock lock;
    if (!sdcard::ready()) { apiError(web, 503, "No SD card"); return; }
    DIR *dir = opendir(full(path).c_str());
    if (!dir) { apiError(web, 404, "Folder not found"); return; }
    web.sendHeader("Cache-Control", "no-store");
    web.setContentLength(CONTENT_LENGTH_UNKNOWN);
    web.send(200, "application/json", "");
    String chunk;
    {
      StaticJsonDocument<320> head;
      head.set(path);
      chunk = "{\"path\":";
      serializeJson(head, chunk);
      chunk += ",\"entries\":[";
    }
    int n = 0;
    bool more = false;
    for (struct dirent *entry; (entry = readdir(dir));) {
      if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
      if (n >= LIST_LIMIT) { more = true; break; }
      struct stat st;
      const String item = path == "/" ? "/" + String(entry->d_name) : path + "/" + entry->d_name;
      if (stat(full(item).c_str(), &st) != 0) continue;
      StaticJsonDocument<384> row;
      row["n"] = entry->d_name;
      row["d"] = S_ISDIR(st.st_mode) ? 1 : 0;
      row["s"] = S_ISDIR(st.st_mode) ? 0 : uint32_t(st.st_size);
      row["t"] = uint32_t(st.st_mtime);
      if (n++) chunk += ',';
      serializeJson(row, chunk);
      if (chunk.length() > 1200) { web.sendContent(chunk); chunk = ""; }
    }
    closedir(dir);
    chunk += String("],\"more\":") + (more ? "true" : "false") + "}";
    web.sendContent(chunk);
    web.sendContent("");
  });
  web.on("/api/files/download", HTTP_GET, [&web] {
    String path;
    if (!pathArg(web, web.arg("path").c_str(), path)) return;
    sdcard::Lock lock;
    if (!sdcard::ready()) { apiError(web, 503, "No SD card"); return; }
    if (busy && busy()) { apiError(web, 409, "Stop playback first"); return; }
    sdcard::borrow();
    File file = sdcard::fs().open(path);
    if (!file || file.isDirectory()) { apiError(web, 404, "File not found"); return; }
    web.sendHeader("Content-Disposition", "attachment; filename*=UTF-8''" + percentEncode(baseName(path)));
    web.sendHeader("Cache-Control", "no-store");
    web.streamFile(file, mimeOf(path));
    file.close();
  });
  web.on("/api/files/delete", HTTP_POST, [&web] {
    DynamicJsonDocument doc(768);
    if (!jsonRequest(web, doc) || !cardForChange(web)) return;
    String path;
    if (!pathArg(web, doc["path"] | "", path)) return;
    if (path == "/") { apiError(web, 400, "Invalid path"); return; }
    sdcard::Lock lock;
    if (!exists(path)) { apiError(web, 404, "File not found"); return; }
    const bool folder = isDir(path);
    if ((folder ? ::rmdir(full(path).c_str()) : ::unlink(full(path).c_str())) != 0) {
      apiError(web, 409, folder ? "Folder not empty" : "Delete failed");
      return;
    }
    web.send(200, "application/json", "{\"deleted\":true}");
  });
  web.on("/api/files/rename", HTTP_POST, [&web] {
    DynamicJsonDocument doc(1024);
    if (!jsonRequest(web, doc) || !cardForChange(web)) return;
    String from, to;
    if (!pathArg(web, doc["from"] | "", from) || !pathArg(web, doc["to"] | "", to)) return;
    if (from == "/" || to == "/" || to.startsWith(from + "/")) { apiError(web, 400, "Invalid path"); return; }
    sdcard::Lock lock;
    if (!exists(from)) { apiError(web, 404, "File not found"); return; }
    if (exists(to)) { apiError(web, 409, "File exists"); return; }
    if (!isDir(parentOf(to))) { apiError(web, 404, "Folder not found"); return; }
    if (::rename(full(from).c_str(), full(to).c_str()) != 0) { apiError(web, 500, "Rename failed"); return; }
    web.send(200, "application/json", "{\"renamed\":true}");
  });
  web.on("/api/files/mkdir", HTTP_POST, [&web] {
    DynamicJsonDocument doc(768);
    if (!jsonRequest(web, doc) || !cardForChange(web)) return;
    String path;
    if (!pathArg(web, doc["path"] | "", path)) return;
    sdcard::Lock lock;
    if (path == "/" || exists(path)) { apiError(web, 409, "File exists"); return; }
    if (!isDir(parentOf(path))) { apiError(web, 404, "Folder not found"); return; }
    if (::mkdir(full(path).c_str(), 0755) != 0) { apiError(web, 500, "Cannot create the folder"); return; }
    web.send(200, "application/json", "{\"created\":true}");
  });
  web.addHandler(new UploadHandler());
}
}  // namespace sdfiles
