/*
  AudioFileSourceICYStream
  Streaming Shoutcast ICY source
  
  Copyright (C) 2017  Earle F. Philhower, III

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#if defined(ESP32) || defined(ESP8266)

#ifdef _GNU_SOURCE
#undef _GNU_SOURCE
#endif
#define _GNU_SOURCE

#include "AudioFileSourceICYStream.h"
#include <string.h>

AudioFileSourceICYStream::AudioFileSourceICYStream()
{
  pos = 0;
  reconnectTries = 0;
  saveURL[0] = 0;
}

AudioFileSourceICYStream::AudioFileSourceICYStream(const char *url)
{
  saveURL[0] = 0;
  reconnectTries = 0;
  open(url);
}

bool AudioFileSourceICYStream::open(const char *url)
{
  static const char *hdr[] = { "icy-metaint", "icy-name", "icy-genre", "icy-br", "Location" };
  pos = 0;
  // Oriel: redirects are followed here, not by HTTPClient, which cannot switch between http://
  // and https:// (many stations redirect their http:// address to an https:// one).
  String target = url;
  int code = -1;
  for (int hop = 0; hop < 4; ++hop) {
    http.end();
    stopClients();
    WiFiClient *c = clientFor(target.c_str());
    if (!c || !http.begin(*c, target)) {
      cb.st(STATUS_HTTPFAIL, PSTR("Can't open HTTP request"));
      return false;
    }
    http.addHeader("Icy-MetaData", "1");
    http.collectHeaders( hdr, 5 );
    http.setReuse(true);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    code = http.GET();
    if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308) break;
    String next = http.header("Location");
    if (next.isEmpty()) break;
    if (next.startsWith("/")) {  // same scheme and host
      const int hostEnd = target.indexOf('/', target.indexOf("://") + 3);
      next = (hostEnd < 0 ? target : target.substring(0, hostEnd)) + next;
    }
    target = next;
  }
  if (code != HTTP_CODE_OK) {
    http.end();
    cb.st(STATUS_HTTPFAIL, PSTR("Can't open HTTP request"));
    return false;
  }
  if (http.hasHeader(hdr[0])) {
    String ret = http.header(hdr[0]);
    icyMetaInt = ret.toInt();
  } else {
    icyMetaInt = 0;
  }
  if (http.hasHeader(hdr[1])) {
    String ret = http.header(hdr[1]);
//    cb.md("SiteName", false, ret.c_str());
  }
  if (http.hasHeader(hdr[2])) {
    String ret = http.header(hdr[2]);
//    cb.md("Genre", false, ret.c_str());
  }
  if (http.hasHeader(hdr[3])) {
    String ret = http.header(hdr[3]);
//    cb.md("Bitrate", false, ret.c_str());
  }

  icyByteCount = 0;
  mdLeft = -1;
  mdFill = 0;
  size = http.getSize();
  strncpy(saveURL, target.c_str(), sizeof(saveURL));
  saveURL[sizeof(saveURL)-1] = 0;
  return true;
}

AudioFileSourceICYStream::~AudioFileSourceICYStream()
{
  http.end();
}

uint32_t AudioFileSourceICYStream::readInternal(void *data, uint32_t len, bool nonBlock)
{
  // Ensure we can't possibly read 2 ICY headers in a single go #355
  if (icyMetaInt > 1) {
    len = std::min((int)(icyMetaInt >> 1), (int)len);
  }
retry:
  if (!http.connected()) {
    cb.st(STATUS_DISCONNECTED, PSTR("Stream disconnected"));
    http.end();
    for (int i = 0; i < reconnectTries; i++) {
      char buff[64];
      sprintf_P(buff, PSTR("Attempting to reconnect, try %d"), i);
      cb.st(STATUS_RECONNECTING, buff);
      delay(reconnectDelayMs);
      if (open(saveURL)) {
        cb.st(STATUS_RECONNECTED, PSTR("Stream reconnected"));
        break;
      }
    }
    if (!http.connected()) {
      cb.st(STATUS_DISCONNECTED, PSTR("Unable to reconnect"));
      return 0;
    }
  }
  if ((size > 0) && (pos >= size)) return 0;

#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  NetworkClient *stream = http.getStreamPtr();
#else
  WiFiClient *stream = http.getStreamPtr();
#endif

  // Can't read past EOF...
  if ( (size > 0) && (len > (uint32_t)(pos - size)) ) len = pos - size;

  if (!nonBlock) {
    int start = millis();
    while ((stream->available() < (int)len) && (millis() - start < 500)) delay(1);  // Oriel: yield() starved IDLE0
  }

  size_t avail = stream->available();
  if (!nonBlock && !avail) {
    cb.st(STATUS_NODATA, PSTR("No stream data available"));
    http.end();
    goto retry;
  }
  if (avail == 0) return 0;

  // Oriel: never waits here. Audio up to the next metadata block, then the block (length
  // byte and body) as far as it has arrived; the next call goes on where this one stopped.
  uint8_t *out = reinterpret_cast<uint8_t *>(data);
  int read = 0;
  while (len > 0) {
    if (mdLeft == -2) {  // the length byte: 16-byte units of metadata
      uint8_t c;
      if (stream->read(&c, 1) != 1) break;
      mdLeft = c * 16;
      mdFill = 0;
      if (!mdLeft) metadataDone();
      continue;
    }
    if (mdLeft >= 0) {  // the metadata body
      uint8_t chunk[64];
      const int want = mdLeft < (int)sizeof(chunk) ? mdLeft : (int)sizeof(chunk);
      const int got = stream->read(chunk, want);
      if (got <= 0) break;
      const int keep = std::min(got, (int)sizeof(mdBuf) - 1 - mdFill);
      if (keep > 0) { memcpy(mdBuf + mdFill, chunk, keep); mdFill += keep; }
      mdLeft -= got;
      if (!mdLeft) metadataDone();
      continue;
    }
    int toRead = (int)len;
    if (icyMetaInt > 0) toRead = std::min(toRead, icyMetaInt - icyByteCount);
    if (toRead <= 0) { mdLeft = -2; continue; }
    const int got = stream->read(out, toRead);
    if (got <= 0) break;
    out += got;
    read += got;
    pos += got;
    len -= got;
    icyByteCount += got;
    if (icyMetaInt > 0 && icyByteCount >= icyMetaInt) mdLeft = -2;
    if (got < toRead) break;  // all there is for now
  }
  return read;
}

// A whole metadata block has arrived: StreamTitle='...'; to the callback.
void AudioFileSourceICYStream::metadataDone()
{
  mdLeft = -1;
  icyByteCount = 0;
  mdBuf[mdFill] = 0;
  char *header = strstr(mdBuf, "StreamTitle=");
  mdFill = 0;
  if (!header) return;
  char *p = header + 12;
  if (*p == '\'' || *p == '"') {
    const char closing[] = { *p, ';', '\0' };
    char *psz = strstr(p + 1, closing);
    if (!psz) psz = strchr(p + 1, ';');
    if (psz) *psz = '\0';
    p++;
  } else {
    char *psz = strchr(p, ';');
    if (psz) *psz = '\0';
  }
  cb.md("StreamTitle", false, p);
}

#endif
