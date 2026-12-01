#pragma once
// HLS (.m3u8) source for the web radio and .m3u / .pls playlist resolution.
//
// A downloader task (core 0) reads the media playlist, fetches each segment over HTTP(S),
// extracts the audio (MPEG-TS -> ADTS AAC or MPEG audio, or "packed audio" segments) and
// writes it into a ring buffer. The decoder (radio task, core 1) reads the ring through the
// AudioFileSource interface, so segment downloads and playlist reloads never stall audio.
#include <Arduino.h>
#include <AudioFileSource.h>
#include "radio_ring.h"

class HTTPClient;
class WiFiClient;
class WiFiClientSecure;

namespace radio {
namespace hls {
enum Format : uint8_t { UNKNOWN = 0, ADTS_AAC = 1, MPEG_AUDIO = 2 };

// An HTTP or HTTPS connection kept open between requests to the same host (keep-alive):
// HTTPS stations then pay for one TLS handshake, not one per segment.
class Connection {
 public:
  Connection();
  ~Connection();
  Connection(const Connection &) = delete;
  Connection &operator=(const Connection &) = delete;
  // A request for url on the kept connection, or on a new one for another host or scheme.
  // nullptr (and error) when the URL is not http(s) or memory is short.
  HTTPClient *begin(const String &url, String &error);
  void stop();  // closes the connection
  bool connected();
  bool reused() const { return reused_; }  // the last begin() went down an open connection
  bool secure() const { return secure_; }

 private:
  WiFiClient *client();
  WiFiClient *plain_ = nullptr;
  WiFiClientSecure *tls_ = nullptr;
  HTTPClient *http_ = nullptr;
  String origin_;
  bool secure_ = false, reused_ = false;
};
// Downloads a small text resource (playlist) over HTTP(S), following redirects (also between
// http:// and https://). The first form uses (and keeps open) the given connection.
bool fetchText(Connection &connection, const String &url, String &body, size_t limit, String &error);
bool fetchText(const String &url, String &body, size_t limit, String &error);
// Resolves a possibly relative URI against the URL of the playlist that listed it.
String resolve(const String &base, const String &uri);
// Path ends with .m3u8 / .m3u / .pls (query ignored).
bool endsWith(const String &url, const char *extension);
// First stream URL listed in an .m3u or .pls body (resolved); empty if none.
String firstEntry(const String &playlistUrl, const String &body);

class Source : public AudioFileSource {
 public:
  explicit Source(volatile bool *cancel);
  ~Source() override;
  // Loads the (master and) media playlist, starts the downloader and waits up to 15 s for
  // the first audio bytes so format() is known before a decoder is chosen.
  bool open(const char *url) override;
  uint32_t read(void *data, uint32_t len) override;
  bool seek(int32_t, int) override { return false; }
  bool close() override;
  bool isOpen() override { return opened_; }
  uint32_t getSize() override { return 0; }
  uint32_t getPos() override { return position_; }
  Format format() const { return format_; }
  const String &error() const { return error_; }
  size_t buffered() { return available(); }  // bytes waiting in the ring
  size_t capacity() const { return capacity_; }
  uint32_t underruns() const { return underruns_; }
  uint32_t received() const { return received_; }  // audio bytes written into the ring so far
  // Called every few milliseconds while read() waits for data (the output sends silence).
  void onWait(void (*idle)(void *), void *context) {
    idle_ = idle;
    idleContext_ = context;
  }

 private:
  static void task(void *self);
  void run();
  bool reloadPlaylist();
  void reloadWhileFull();  // from write(): refresh a short queue while the ring is full
  bool downloadSegment(const String &url);
  void demux(const uint8_t *data, size_t length);
  void packet(const uint8_t *p);
  bool write(const uint8_t *data, size_t length);  // blocks while the ring is full
  size_t available();

  volatile bool *cancel_;
  volatile bool stop_ = false, running_ = false, failed_ = false;
  bool opened_ = false;
  uint32_t position_ = 0, underruns_ = 0, received_ = 0, reloadedAt_ = 0;
  // Segment connection, kept open between segments of the same host (HTTP keep-alive);
  // over HTTPS the playlist reloads use it too (between segments), so one TLS session runs.
  Connection *segment_ = nullptr;
  void (*idle_)(void *) = nullptr;
  void *idleContext_ = nullptr;
  String media_, error_;
  // Segment queue (live window): sequence numbers and URLs.
  static constexpr int QUEUE = 6;
  String queue_[QUEUE];
  int queued_ = 0;
  uint32_t nextSequence_ = 0;
  bool haveSequence_ = false, ended_ = false;
  uint32_t targetMs_ = 6000;
  // Demuxer state.
  uint8_t packet_[188];
  int packetFill_ = 0;
  bool transport_ = true, firstBytes_ = true;
  size_t skipId3_ = 0;
  int pmtPid_ = -1, audioPid_ = -1;
  volatile Format format_ = UNKNOWN;
  // Ring buffer: single producer (downloader), single consumer (decoder).
  RingStorage ring_;
  size_t capacity_ = 0, head_ = 0, tail_ = 0;
  volatile size_t count_ = 0;
  portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
  TaskHandle_t handle_ = nullptr;
};
}  // namespace hls
}  // namespace radio
