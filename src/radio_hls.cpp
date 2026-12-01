#include "radio_hls.h"
#include "serial_log.h"
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <new>
#include "cert_bundle.h"

namespace radio {
namespace hls {
namespace {
// The ring is the only cushion between two segments: while one is being fetched nothing new
// arrives until the next connection is up, which took over 2 s often enough to be heard with
// a 16 KB ring (2 s of 64 kbit/s audio). 32 KB when the heap has it.
constexpr uint32_t READ_TIMEOUT_MS = 15000;
const char *USER_AGENT = "Mozilla/5.0 (compatible; Oriel radio)";

String lower(String value) {
  value.toLowerCase();
  return value;
}
// Iterates the lines of a playlist body (CR/LF tolerant).
template <typename F> void eachLine(const String &body, F f) {
  int start = 0;
  const int length = body.length();
  while (start < length) {
    int end = body.indexOf('\n', start);
    if (end < 0) end = length;
    String line = body.substring(start, end);
    line.trim();
    start = end + 1;
    if (line.length() && !f(line)) return;
  }
}
}  // namespace

bool endsWith(const String &url, const char *extension) {
  String path = lower(url);
  const int query = path.indexOf('?');
  if (query >= 0) path.remove(query);
  return path.endsWith(extension);
}

String resolve(const String &base, const String &uri) {
  if (uri.startsWith("http://") || uri.startsWith("https://")) return uri;
  const int scheme = base.indexOf("://");
  if (scheme < 0) return uri;
  int hostEnd = base.indexOf('/', scheme + 3);
  if (hostEnd < 0) hostEnd = base.length();
  if (uri.startsWith("//")) return base.substring(0, scheme + 1) + uri;
  if (uri.startsWith("/")) return base.substring(0, hostEnd) + uri;
  String directory = base;
  const int query = directory.indexOf('?');
  if (query >= 0) directory.remove(query);
  const int slash = directory.lastIndexOf('/');
  if (slash >= hostEnd) directory.remove(slash + 1);
  else directory += '/';
  return directory + uri;
}

Connection::Connection() {
  plain_ = new (std::nothrow) WiFiClient;
  http_ = new (std::nothrow) HTTPClient;
  if (plain_) plain_->setTimeout(5);
  if (http_) {
    http_->setConnectTimeout(5000);
    http_->setTimeout(8000);
    http_->setUserAgent(USER_AGENT);
    http_->setReuse(true);
    static const char *keep[] = {"Location"};
    http_->collectHeaders(keep, 1);
  }
}

Connection::~Connection() {
  stop();
  delete http_;
  delete tls_;
  delete plain_;
}

void Connection::stop() {
  if (http_) http_->end();
  if (plain_) plain_->stop();
  if (tls_) tls_->stop();
}

WiFiClient *Connection::client() { return secure_ ? static_cast<WiFiClient *>(tls_) : plain_; }

bool Connection::connected() {
  WiFiClient *c = client();
  return c && c->connected();
}

HTTPClient *Connection::begin(const String &url, String &error) {
  const bool https = url.startsWith("https://");
  if (!https && !url.startsWith("http://")) {
    error = "url";
    return nullptr;
  }
  if (!http_ || !plain_) {
    error = "memory";
    return nullptr;
  }
  const int hostEnd = url.indexOf('/', https ? 8 : 7);
  const String origin = hostEnd < 0 ? url : url.substring(0, hostEnd);
  if (origin != origin_ || https != secure_) stop();
  origin_ = origin;
  secure_ = https;
  if (https && !tls_) {
    // One TLS session for the playlist and every segment: a handshake takes ~40 KB of heap
    // and up to a second of CPU, so it happens once per host, not once per segment.
    tls_ = new (std::nothrow) WiFiClientSecure;
    if (!tls_) {
      error = "memory";
      return nullptr;
    }
    tls_->setCACertBundle(certBundle);
    tls_->setHandshakeTimeout(12);
    tls_->setTimeout(8);
  }
  reused_ = connected();
  if (!http_->begin(*client(), url)) {
    error = "url";
    return nullptr;
  }
  return http_;
}

bool fetchText(Connection &connection, const String &url, String &body, size_t limit, String &error) {
  body = "";
  // Redirects are followed here: HTTPClient cannot switch between http:// and https://.
  String target = url;
  HTTPClient *http = nullptr;
  int status = -1;
  for (int hop = 0; hop < 4; ++hop) {
    http = connection.begin(target, error);
    if (!http) return false;
    http->setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    status = http->GET();
    if (status < 0 && connection.reused()) {  // the server closed the idle connection
      connection.stop();
      http = connection.begin(target, error);
      if (!http) return false;
      http->setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
      status = http->GET();
    }
    if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) break;
    const String next = http->header("Location");
    connection.stop();
    if (next.isEmpty()) break;
    target = resolve(target, next);
  }
  if (status != 200) {
    error = status < 0 && target.startsWith("https://") ? String("tls") : "HTTP " + String(status);
    connection.stop();
    return false;
  }
  const int size = http->getSize();
  if (size > int(limit)) {
    error = "large";
    connection.stop();
    return false;
  }
  body.reserve(size > 0 ? size : 2048);
  WiFiClient *stream = http->getStreamPtr();
  char buffer[256];
  uint32_t lastData = millis();
  while (http->connected() || stream->available()) {
    const int available = stream->available();
    if (available > 0) {
      const int n = stream->read(reinterpret_cast<uint8_t *>(buffer), min(available, int(sizeof(buffer))));
      if (n <= 0) {
        // Data waiting but no memory to take it in: give the heap (and IDLE0) time.
        if (millis() - lastData > 5000) break;
        vTaskDelay(pdMS_TO_TICKS(20));
        continue;
      }
      body.concat(buffer, n);
      if (body.length() > limit) {
        error = "large";
        connection.stop();
        return false;
      }
      lastData = millis();
      if (size > 0 && int(body.length()) >= size) break;
    } else {
      if (millis() - lastData > 5000) break;
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  }
  // Kept for the next request only when the body ended where its length said.
  if (size > 0 && int(body.length()) == size) http->end();
  else connection.stop();
  if (body.isEmpty()) error = "empty";
  return !body.isEmpty();
}

bool fetchText(const String &url, String &body, size_t limit, String &error) {
  Connection connection;
  return fetchText(connection, url, body, limit, error);
}

String firstEntry(const String &playlistUrl, const String &body) {
  String found;
  const bool pls = endsWith(playlistUrl, ".pls") || body.indexOf("[playlist]") >= 0;
  eachLine(body, [&](const String &line) {
    if (pls) {
      if (lower(line).startsWith("file") && line.indexOf('=') > 0) {
        found = line.substring(line.indexOf('=') + 1);
        found.trim();
        return false;
      }
    } else if (line[0] != '#') {
      found = line;
      return false;
    }
    return true;
  });
  return found.length() ? resolve(playlistUrl, found) : String();
}

// ---- Source -------------------------------------------------------------------------
Source::Source(volatile bool *cancel) : cancel_(cancel) {
  ring_.begin();
  capacity_ = ring_.size();
}
Source::~Source() {
  close();
}

size_t Source::available() {
  portENTER_CRITICAL(&lock_);
  const size_t n = count_;
  portEXIT_CRITICAL(&lock_);
  return n;
}

bool Source::open(const char *url) {
  if (!capacity_) {
    error_ = "memory";
    return false;
  }
  media_ = url;
  String body;
  if (!fetchText(media_, body, 16384, error_)) return false;
  if (body.indexOf("#EXT-X-STREAM-INF") >= 0) {
    // Master playlist: take the lowest-bandwidth variant (radio needs no more).
    String best;
    long bestBandwidth = -1;
    bool next = false;
    long bandwidth = 0;
    eachLine(body, [&](const String &line) {
      if (line.startsWith("#EXT-X-STREAM-INF")) {
        const int at = line.indexOf("BANDWIDTH=");
        bandwidth = at >= 0 ? line.substring(at + 10).toInt() : 0;
        next = true;
      } else if (next && line[0] != '#') {
        if (bestBandwidth < 0 || bandwidth < bestBandwidth) {
          bestBandwidth = bandwidth;
          best = line;
        }
        next = false;
      }
      return true;
    });
    if (best.isEmpty()) {
      error_ = "playlist";
      return false;
    }
    media_ = resolve(media_, best);
    logOut.printf("RADIO_HLS variant bandwidth=%ld url=%s\n", bestBandwidth, media_.c_str());
    if (!fetchText(media_, body, 16384, error_)) return false;
  }
  if (body.indexOf("#EXT-X-KEY:METHOD=AES") >= 0 || body.indexOf("#EXT-X-KEY:METHOD=SAMPLE") >= 0) {
    error_ = "encrypted";
    return false;
  }
  if (body.indexOf("#EXTINF") < 0) {
    error_ = "playlist";
    return false;
  }
  // First segment line, for the log.
  String sample;
  eachLine(body, [&](const String &line) {
    if (line[0] == '#') return true;
    sample = line;
    return false;
  });
  logOut.printf("RADIO_HLS playlist bytes=%u first=%s\n", unsigned(body.length()), sample.c_str());
  // Parse the window (live: start three segments from the end).
  {
    long mediaSequence = 0;
    int segments = 0;
    eachLine(body, [&](const String &line) {
      if (line.startsWith("#EXT-X-MEDIA-SEQUENCE:")) mediaSequence = line.substring(22).toInt();
      else if (line.startsWith("#EXT-X-TARGETDURATION:")) targetMs_ = max(1L, line.substring(22).toInt()) * 1000UL;
      else if (line.startsWith("#EXT-X-ENDLIST")) ended_ = true;
      else if (line[0] != '#') ++segments;
      return true;
    });
    nextSequence_ = mediaSequence + (ended_ ? 0 : max(0, segments - 3));
    haveSequence_ = true;
    long sequence = mediaSequence;
    eachLine(body, [&](const String &line) {
      if (line[0] == '#') return true;
      if (sequence >= long(nextSequence_) && queued_ < QUEUE) {
        queue_[queued_++] = resolve(media_, line);
        nextSequence_ = sequence + 1;
      }
      ++sequence;
      return true;
    });
  }
  running_ = true;
  // Plain HTTP used ~2.6 KB of 6 KB; a TLS handshake needs several KB more.
  if (xTaskCreatePinnedToCore(task, "hls", 10240, this, 1, &handle_, 0) != pdPASS) {
    running_ = false;
    error_ = "memory";
    return false;
  }
  // Wait for the format and half a ring of audio, so the right decoder starts with data in
  // hand.
  const uint32_t started = millis();
  while (millis() - started < READ_TIMEOUT_MS) {
    if (format_ != UNKNOWN && (available() >= capacity_ / 2 || !running_)) break;
    if (failed_ || !running_ || (cancel_ && *cancel_)) break;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  if (format_ == UNKNOWN || !available()) {
    if (error_.isEmpty()) error_ = format_ == UNKNOWN ? "format" : "timeout";
    close();
    return false;
  }
  opened_ = true;
  logOut.printf("RADIO_HLS ready format=%s buffered=%u ring=%u target=%lu ms\n",
                format_ == ADTS_AAC ? "aac" : "mpeg", unsigned(available()), unsigned(capacity_),
                (unsigned long)targetMs_);
  return true;
}

bool Source::close() {
  stop_ = true;
  // The downloader can sit in a 5 s connect timeout; never free the ring under it.
  const uint32_t started = millis();
  while (running_ && millis() - started < 12000) vTaskDelay(pdMS_TO_TICKS(10));
  opened_ = false;
  return true;
}

uint32_t Source::read(void *data, uint32_t len) {
  size_t n = available();
  if (!n) {
    // The ring ran dry: wait until it is half full again instead of playing each trickle as
    // it comes in. The output sends silence meanwhile.
    const uint32_t began = millis();
    while ((n = available()) < capacity_ / 2) {
      if (n && (failed_ || !running_)) break;  // the end of the stream: play what is left
      if (failed_ || !running_ || (cancel_ && *cancel_) || stop_) return 0;
      if (millis() - began > READ_TIMEOUT_MS) {
        if (n) break;
        return 0;
      }
      if (idle_) idle_(idleContext_);
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    ++underruns_;
    logOut.printf("RADIO_HLS rebuffer waited=%lu ms buffered=%u\n", (unsigned long)(millis() - began), unsigned(n));
  }
  n = min(n, size_t(len));
  uint8_t *out = static_cast<uint8_t *>(data);
  const size_t first = min(n, capacity_ - tail_);
  ring_.read(tail_, out, first);
  if (n > first) ring_.read(0, out + first, n - first);
  tail_ = (tail_ + n) % capacity_;
  portENTER_CRITICAL(&lock_);
  count_ -= n;
  portEXIT_CRITICAL(&lock_);
  position_ += n;
  return n;
}

bool Source::write(const uint8_t *data, size_t length) {
  while (length) {
    size_t space;
    while (!(space = capacity_ - available())) {
      if (stop_) return false;
      reloadWhileFull();
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    const size_t n = min(length, space);
    const size_t first = min(n, capacity_ - head_);
    ring_.write(head_, data, first);
    if (n > first) ring_.write(0, data + first, n - first);
    head_ = (head_ + n) % capacity_;
    portENTER_CRITICAL(&lock_);
    count_ += n;
    portEXIT_CRITICAL(&lock_);
    received_ += n;
    data += n;
    length -= n;
  }
  return true;
}

void Source::task(void *self) {
  static_cast<Source *>(self)->run();
  vTaskDelete(nullptr);
}

void Source::run() {
  Connection connection;
  segment_ = &connection;
  int failures = 0;
  while (!stop_) {
    if (!queued_) {
      if (ended_) break;  // VOD playlist finished
      reloadedAt_ = millis();
      if (!reloadPlaylist()) {
        if (++failures > 5) { failed_ = true; break; }
        for (int i = 0; i < 10 && !stop_; ++i) vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
      if (!queued_) {
        // Nothing new yet: ask again in half a target duration, at most 2 s (the ring holds
        // only a few seconds).
        for (uint32_t t = 0; t < min(targetMs_ / 2, uint32_t(2000)) && !stop_; t += 100) vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
    }
    const String url = queue_[0];
    for (int i = 1; i < queued_; ++i) queue_[i - 1] = queue_[i];
    queue_[--queued_] = String();
    if (downloadSegment(url)) failures = 0;
    else if (!stop_ && ++failures > 5) { failed_ = true; break; }
  }
  if (failed_) logOut.printf("RADIO_HLS failed error=%s\n", error_.c_str());
  segment_ = nullptr;
  connection.stop();
  running_ = false;
}
// While a segment is held back by a full ring, its connection idles and the ring covers
// seconds of audio: the moment to refresh the playlist when the segment being fetched is the
// last one known. Otherwise the refresh happens between two segments, where its round trip
// adds to the time the ring has to cover.
void Source::reloadWhileFull() {
  // Over HTTPS a second connection would mean a second TLS session (~25 KB more): the reload
  // waits until the segment is done and goes down the same connection.
  if (segment_ && segment_->secure()) return;
  if (ended_ || queued_ || uint32_t(millis() - reloadedAt_) < targetMs_ / 2) return;
  reloadedAt_ = millis();
  const uint32_t began = millis();
  const bool ok = reloadPlaylist();
  logOut.printf("RADIO_HLS reload ok=%d queued=%d took=%lu ms\n", ok, queued_, (unsigned long)(millis() - began));
}

bool Source::reloadPlaylist() {
  String body;
  // Between segments (the connection is idle) the segment connection serves the playlist
  // when it is HTTPS; mid-segment (reloadWhileFull, HTTP only) a separate one does.
  const bool between = segment_ && segment_->secure() && !queued_;
  if (!(between ? fetchText(*segment_, media_, body, 16384, error_) : fetchText(media_, body, 16384, error_)))
    return false;
  long sequence = 0;
  eachLine(body, [&](const String &line) {
    if (line.startsWith("#EXT-X-MEDIA-SEQUENCE:")) sequence = line.substring(22).toInt();
    else if (line.startsWith("#EXT-X-ENDLIST")) ended_ = true;
    return true;
  });
  // Fell behind the live window (slow network): jump to its start.
  if (sequence > long(nextSequence_)) nextSequence_ = sequence;
  eachLine(body, [&](const String &line) {
    if (line[0] == '#') return true;
    if (sequence >= long(nextSequence_) && queued_ < QUEUE) {
      queue_[queued_++] = resolve(media_, line);
      nextSequence_ = sequence + 1;
    }
    ++sequence;
    return true;
  });
  return true;
}

bool Source::downloadSegment(const String &url) {
  Connection &connection = *segment_;
  // The open connection is reused for the next segment of the same host; another host or
  // scheme gets a new one (Connection::begin).
  const uint32_t asked = millis();
  int status = -1;
  HTTPClient *request = connection.begin(url, error_);
  bool reused = connection.reused();
  if (request) {
    request->setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    status = request->GET();
  }
  if (status < 0 && reused) {  // the server closed the idle connection: once more, on a new one
    connection.stop();
    reused = false;
    request = connection.begin(url, error_);
    if (request) {
      request->setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
      status = request->GET();
    }
  }
  if (!request) return false;
  if (status != 200) {
    error_ = status < 0 && url.startsWith("https://") ? String("tls") : "HTTP " + String(status);
    logOut.printf("RADIO_HLS segment status=%d\n", status);
    connection.stop();
    return false;
  }
  HTTPClient &http = *request;
  int remaining = http.getSize();
  const int size = remaining;
  const uint32_t began = millis();
  WiFiClient *stream = http.getStreamPtr();
  packetFill_ = 0;
  firstBytes_ = true;
  uint8_t buffer[512];
  uint32_t lastData = millis();
  bool ok = true;
  while (!stop_ && (http.connected() || stream->available()) && remaining != 0) {
    const int available = stream->available();
    if (available > 0) {
      int want = min(available, int(sizeof(buffer)));
      if (remaining > 0) want = min(want, remaining);
      const int n = stream->read(buffer, want);
      if (n > 0) {
        demux(buffer, n);
        if (remaining > 0) remaining -= n;
        lastData = millis();
      } else {
        // The socket has data but its receive buffer could not be allocated (heap
        // exhausted): this loop spun without yielding and the watchdog reset the board.
        if (millis() - lastData > 8000) { ok = false; break; }
        vTaskDelay(pdMS_TO_TICKS(20));
      }
    } else {
      if (millis() - lastData > 8000) { ok = false; break; }
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  }
  http.end();
  // An unread body or an unknown length leaves the connection in an unknown state.
  if (remaining != 0 || size < 0) connection.stop();
  // One line per segment: its size, the time until the server answered (reused: over the
  // kept connection), the time the body took (a full ring holds the download back, so this is
  // close to the segment's playing time), the ring level at the end and the least free stack.
  logOut.printf("RADIO_HLS segment bytes=%d connect=%lu ms reused=%d body=%lu ms ring=%u ok=%d stack=%u\n", size,
                (unsigned long)(began - asked), reused, (unsigned long)(millis() - began), unsigned(available()), ok,
                unsigned(uxTaskGetStackHighWaterMark(nullptr)));
  return ok;
}

void Source::demux(const uint8_t *data, size_t length) {
  if (firstBytes_ && length) {
    firstBytes_ = false;
    transport_ = data[0] == 0x47;
    skipId3_ = 0;
    // "Packed audio" segments (.aac / .mp3) start with an ID3 timestamp tag.
    if (!transport_ && length >= 10 && !memcmp(data, "ID3", 3))
      skipId3_ = 10 + ((data[6] & 0x7f) << 21 | (data[7] & 0x7f) << 14 | (data[8] & 0x7f) << 7 | (data[9] & 0x7f));
  }
  if (!transport_) {
    const size_t skip = min(skipId3_, length);
    skipId3_ -= skip;
    data += skip;
    length -= skip;
    if (!length) return;
    if (format_ == UNKNOWN) {
      for (size_t i = 0; i + 1 < length; ++i) {
        if (data[i] != 0xFF) continue;
        if ((data[i + 1] & 0xF6) == 0xF0) { format_ = ADTS_AAC; break; }
        if ((data[i + 1] & 0xE0) == 0xE0) { format_ = MPEG_AUDIO; break; }
      }
    }
    write(data, length);
    return;
  }
  size_t i = 0;
  while (i < length && !stop_) {
    const size_t take = min(size_t(188 - packetFill_), length - i);
    memcpy(packet_ + packetFill_, data + i, take);
    packetFill_ += take;
    i += take;
    if (packetFill_ < 188) break;
    if (packet_[0] == 0x47) {
      packet(packet_);
      packetFill_ = 0;
    } else {
      // Lost sync: drop bytes up to the next 0x47.
      int j = 1;
      while (j < 188 && packet_[j] != 0x47) ++j;
      memmove(packet_, packet_ + j, 188 - j);
      packetFill_ = 188 - j;
    }
  }
}

void Source::packet(const uint8_t *p) {
  const bool start = p[1] & 0x40;
  const int pid = ((p[1] & 0x1F) << 8) | p[2];
  const int control = (p[3] >> 4) & 3;
  int offset = 4;
  if (control & 2) offset += 1 + p[4];
  if (!(control & 1) || offset >= 188) return;
  if (pid == 0) {  // PAT -> PMT PID of the first program
    if (!start) return;
    offset += 1 + p[offset];
    if (offset + 8 > 188) return;
    const int sectionLength = ((p[offset + 1] & 0x0F) << 8) | p[offset + 2];
    const int end = min(188, offset + 3 + sectionLength - 4);
    for (int k = offset + 8; k + 4 <= end; k += 4) {
      const int program = (p[k] << 8) | p[k + 1];
      if (program) {
        pmtPid_ = ((p[k + 2] & 0x1F) << 8) | p[k + 3];
        break;
      }
    }
    return;
  }
  if (pid == pmtPid_) {  // PMT -> audio PID and its stream type
    if (!start) return;
    offset += 1 + p[offset];
    if (offset + 12 > 188) return;
    const int sectionLength = ((p[offset + 1] & 0x0F) << 8) | p[offset + 2];
    const int programInfo = ((p[offset + 10] & 0x0F) << 8) | p[offset + 11];
    const int end = min(188, offset + 3 + sectionLength - 4);
    int foundPid = -1;
    Format found = UNKNOWN;
    for (int k = offset + 12 + programInfo; k + 5 <= end;) {
      const int type = p[k], elementary = ((p[k + 1] & 0x1F) << 8) | p[k + 2];
      const int info = ((p[k + 3] & 0x0F) << 8) | p[k + 4];
      if (type == 0x0F) { foundPid = elementary; found = ADTS_AAC; break; }
      if ((type == 0x03 || type == 0x04) && foundPid < 0) { foundPid = elementary; found = MPEG_AUDIO; }
      k += 5 + info;
    }
    if (foundPid >= 0) {
      audioPid_ = foundPid;
      if (format_ == UNKNOWN) {
        format_ = found;
        logOut.printf("RADIO_HLS ts audio pid=%d format=%s\n", foundPid, found == ADTS_AAC ? "aac" : "mpeg");
      }
    } else if (format_ == UNKNOWN) {
      error_ = "format";  // e.g. LATM AAC (0x11), not supported
    }
    return;
  }
  if (pid != audioPid_) return;
  if (start) {  // PES header
    if (offset + 9 > 188 || p[offset] || p[offset + 1] || p[offset + 2] != 1) return;
    offset += 9 + p[offset + 8];
    if (offset >= 188) return;
  }
  write(p + offset, 188 - offset);
}
}  // namespace hls
}  // namespace radio
