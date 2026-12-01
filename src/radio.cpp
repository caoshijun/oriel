#include <memory>
#include "serial_log.h"
#include "radio.h"
#include "sound_calibration.h"
#include "radio_hls.h"
#include "radio_ring.h"
#include <LittleFS.h>
#include <sys/stat.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <driver/dac.h>
#include <driver/i2s.h>
#include <driver/rtc_io.h>
#include <AudioFileSourceICYStream.h>
#include <AudioGeneratorAAC.h>
#include <AudioGeneratorMP3.h>
#include <AudioOutput.h>
#include "sd_card.h"
#include "cert_bundle.h"

namespace radio {
namespace {
// Free heap needed besides the decoder arena: stream buffer / HLS ring (16 KB), DAC DMA
// (12 KB in eight 1.5 KB buffers), HTTP client and TCP buffers. Data fetches are paused while the radio page shows.

SemaphoreHandle_t mutex = nullptr;
volatile int liveVolume = 60;
Status current;
volatile uint32_t changes = 0;
Hook releaseHook = nullptr, restoreHook = nullptr;
TaskHandle_t worker = nullptr;
uint32_t diagFramesPerSecond = 0;
int32_t diagPeak = 0;
QueueHandle_t commands = nullptr;
volatile bool cancelRequested = false;  // a command is waiting: blocking reads give up
// alarm: started by an alarm (not remembered as the last station); volume >= 0 sets the
// live level (the alarm ramp).
struct Command { int8_t type; uint8_t context, category; uint16_t id; bool alarm; int16_t volume; };
enum : int8_t { PLAY = 0, STOP = 1, PLAY_FILE = 2 };
char filePath[sdcard::MAX_PATH + 1] = "";  // the file a PLAY_FILE command plays
uint32_t fileStart = 0, fileStartSecond = 0;  // where it resumes
volatile bool pausedFile = false;
const Command STOPPED = {STOP, 0, 0, 0, false, -1};
// Output levels for the meter on the radio page: one peak every 50 ms of audio.
constexpr int LEVELS = 64;
volatile uint8_t levelRing[LEVELS] = {};
volatile uint8_t levelHead = 0;

// Tolerates calls before begin() (other tasks may ask radio::active() early).
struct Lock {
  SemaphoreHandle_t held;
  Lock() : held(mutex) { if (held) xSemaphoreTake(held, portMAX_DELAY); }
  ~Lock() { if (held) xSemaphoreGive(held); }
};
void touch() { ++changes; }
void setState(State state, Error error = NONE) {
  Lock lock;
  current.state = state;
  current.error = error;
  if (state != State::Playing) current.title[0] = 0;
  touch();
}

// I2S0 in built-in DAC mode, right DAC only (DAC2 = GPIO26). GPIO25 (DAC1) is the touch
// controller's clock on the CYD, so i2s_set_pin(NULL), which enables both DACs, is avoided.
class DacOutput : public AudioOutput {
  bool on_ = false;
  // Frames go to the I2S driver in batches: one i2s_write per 64 frames (1.5 ms at 44.1 kHz)
  // instead of one per sample (44 100 driver calls a second, each taking its lock).
  static constexpr int BATCH = 64;
  uint32_t batch_[BATCH];
  int queued_ = 0;
  bool full_ = false;  // the DMA buffers took no more: the decoder can sleep a few ms
  int64_t lastWrite_ = 0;  // when the DMA buffers last took samples (esp_timer us)
  // Time between two writes to the DMA buffers. Longer than they hold (late) means they ran
  // dry and the DAC played silence: a short drop-out ("a hitch"), logged as AUDIO_LATE.
  void wrote() {
    const int64_t now = esp_timer_get_time();
    if (lastWrite_) {
      const uint32_t gap = uint32_t(now - lastWrite_);
      if (gap > maxGap) maxGap = gap;
      if (hertz && gap > uint64_t(DMA_BUFFERS * DMA_FRAMES) * 1000000ULL / hertz) {
        ++late;
        logOut.printf("AUDIO_LATE gap=%lu ms holds=%lu ms\n", (unsigned long)(gap / 1000),
                      (unsigned long)(uint64_t(DMA_BUFFERS * DMA_FRAMES) * 1000ULL / hertz));
      }
    }
    lastWrite_ = now;
  }
  // What fits into the DMA buffers now (none of it waits).
  void flush() {
    if (!queued_) return;
    size_t written = 0;
    i2s_write(I2S_NUM_0, batch_, queued_ * sizeof(uint32_t), &written, 0);
    const int sent = int(written / sizeof(uint32_t));
    if (sent) wrote();
    if (sent && sent < queued_) memmove(batch_, batch_ + sent, (queued_ - sent) * sizeof(uint32_t));
    queued_ -= sent;
  }
 public:
  static constexpr int DMA_BUFFERS = 8, DMA_FRAMES = 384;
  uint32_t maxGap = 0, late = 0;  // diagnostics (RADIO_STAT / MUSIC_STAT): longest gap in us, drop-outs
  void restartGaps() { lastWrite_ = 0; }  // after a pause: the wait is not a drop-out
  volatile int32_t gain = 128;  // Q8
  uint32_t frames = 0, dropped = 0;
  int32_t peak = 0;  // largest |sample| sent since the last diagnostics line
  int32_t levelPeak = 0;
  uint32_t levelFrames = 0;
  uint32_t limited = 0;  // samples the limiter turned down (diagnostics)
  // Peak limiter, Q15 (32768 = no reduction). Above volume 50 the gain is more than 1, and
  // loud broadcast audio (most MP3 stations sit near full scale) would otherwise be cut off
  // at the top: that hard clipping is heard as crackling. The limiter drops at once to what
  // fits and recovers over about 50 ms.
  int32_t limit = 32768;
  bool begin() override {
    if (on_) return true;
    i2s_config_t config = {};
    config.mode = i2s_mode_t(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_DAC_BUILT_IN);
    config.sample_rate = 44100;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    config.communication_format = i2s_comm_format_t(I2S_COMM_FORMAT_STAND_MSB);
    config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    // 8 x 384 frames: 64 ms at 48 kHz (70 ms at 44.1) that play while the decoder is held
    // up (12 KB of DMA memory; it was 6 x 256, 32 ms at 48 kHz).
    config.dma_buf_count = DMA_BUFFERS;
    config.dma_buf_len = DMA_FRAMES;
    config.use_apll = false;
    config.tx_desc_auto_clear = true;
    if (i2s_driver_install(I2S_NUM_0, &config, 0, nullptr) != ESP_OK) return false;
    i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN);
    i2s_zero_dma_buffer(I2S_NUM_0);
    on_ = true;
    return true;
  }
  bool SetRate(int hz) override {
    hertz = hz;
    if (on_) i2s_set_sample_rates(I2S_NUM_0, hz);
    return true;
  }
  // true once after the DMA buffers were full (the decode loops then sleep longer).
  bool takeFull() {
    const bool was = full_;
    full_ = false;
    return was;
  }
  bool ConsumeSample(int16_t sample[2]) override {
    if (queued_ == BATCH) {
      flush();
      if (queued_ == BATCH) {  // DMA full: the decoder keeps this sample for later
        ++dropped;
        full_ = true;
        return false;
      }
    }
    int16_t pair[2] = {sample[0], sample[1]};
    MakeSampleStereo16(pair);
    int32_t mono = ((int32_t(pair[0]) + pair[1]) / 2 * gain) >> 8;
    const int32_t magnitude = abs(mono);
    if (int64_t(magnitude) * limit > (int64_t(32767) << 15)) {
      limit = int32_t((int64_t(32767) << 15) / magnitude);
      ++limited;
    }
    mono = int32_t((int64_t(mono) * limit) >> 15);
    limit += ((32768 - limit) >> 11) + (limit < 32768);  // release: about 2048 samples
    mono = soundCalibration::capSample(constrain(mono, -32768, 32767), soundCalibration::outputLimit());
    if (abs(mono) > peak) peak = abs(mono);
    if (abs(mono) > levelPeak) levelPeak = abs(mono);
    if (++levelFrames >= hertz / 20) {  // 50 ms of audio: one meter column (square root: loudness)
      levelRing[levelHead % LEVELS] = uint8_t(sqrtf(levelPeak / 32767.0f) * 255.0f + .5f);
      levelHead = uint8_t((levelHead + 1) % LEVELS);
      levelPeak = 0;
      levelFrames = 0;
    }
    const uint16_t value = uint16_t(mono + 0x8000);  // the DAC takes the unsigned top byte
    batch_[queued_++] = (uint32_t(value) << 16) | value;
    ++frames;
    if (queued_ == BATCH) flush();
    return true;
  }
  unsigned rate() const { return hertz; }
  unsigned channelCount() const { return channels; }
  // Mid-scale samples while the decoder waits for data. Left empty, the DMA buffers fall to
  // zero, which the DAC plays as a jump to its lowest level: a click at every pause.
  void silence() {
    if (!on_) return;
    flush();  // what the decoder already produced plays first
    uint32_t block[128];
    for (uint32_t &frame : block) frame = 0x80008000u;
    for (int i = 0; i < 16; ++i) {  // until the DMA buffers are full
      size_t written = 0;
      i2s_write(I2S_NUM_0, block, sizeof(block), &written, 0);
      if (written) wrote();
      if (written < sizeof(block)) break;
    }
  }
  bool stop() override {
    queued_ = 0;
    lastWrite_ = 0;
    if (!on_) return true;
    i2s_zero_dma_buffer(I2S_NUM_0);
    i2s_set_dac_mode(I2S_DAC_CHANNEL_DISABLE);
    i2s_driver_uninstall(I2S_NUM_0);
    dac_output_disable(DAC_CHANNEL_2);
    rtc_gpio_deinit(GPIO_NUM_26);  // back to the GPIO matrix for the LEDC tone player
    on_ = false;
    return true;
  }
};
// Ring between a direct (ICY) stream and the decoder. ESP8266Audio's own buffer drops the
// connection and reconnects as soon as it is empty and the stream has been quiet for half a
// second. Stations that send their audio in blocks a few seconds apart (BBC) hit that about
// 20 s after connecting, once the server's opening burst is used up, and then over and over.
// This ring waits instead: when it runs dry the output plays silence until it is three
// quarters full again. Only a stream that has been quiet for 5 s is opened again, and one that
// stays quiet for 12 s ends. (An extra pause after refilling did not help: the servers that
// stall send no faster than real time, so a full ring only held the connection back.)
class StreamBuffer : public AudioFileSource {
  static constexpr uint32_t RECONNECT_MS = 5000;  // quiet for this long: open the stream again
  static constexpr uint32_t STALL_MS = 12000;     // nothing at all for this long: give up
  AudioFileSource *source_;
  DacOutput *output_;
  String url_;
  RingStorage ring_;
  size_t capacity_ = 0, head_ = 0, tail_ = 0, count_ = 0;
  uint32_t position_ = 0;
  bool started_ = false;

  void fill() {
    while (count_ < capacity_) {
      const size_t space = min(capacity_ - count_, capacity_ - head_);
      uint8_t scratch[512];
      const size_t n = source_->readNonBlock(scratch, min(space, sizeof(scratch)));
      if (n) ring_.write(head_, scratch, n);
      if (!n) break;
      head_ = (head_ + n) % capacity_;
      count_ += n;
      received += n;
      if (n < min(space, sizeof(scratch))) break;
    }
  }
  // Empty ring: false when a command arrived or the stream is gone.
  bool wait() {
    const bool first = !started_;
    started_ = true;
    const size_t target = first ? min(capacity_ / 2, size_t(8192)) : capacity_ * 3 / 4;
    const uint32_t began = millis();
    uint32_t lastData = began;
    size_t seen = count_;
    bool reopened = false;
    for (;;) {
      if (cancelRequested) return false;
      fill();
      uint32_t now = millis();
      if (count_ != seen) {
        seen = count_;
        lastData = now;
      }
      if (count_ >= target) break;
      if (uint32_t(now - lastData) > STALL_MS) {
        if (count_) break;
        return false;
      }
      if (!reopened && uint32_t(now - lastData) > RECONNECT_MS) {
        reopened = true;
        logOut.printf("RADIO_REOPEN quiet=%lu ms open=%d size=%ld pos=%lu\n", (unsigned long)(now - lastData),
                      source_->isOpen(), long(int32_t(source_->getSize())), (unsigned long)source_->getPos());
        source_->close();
        source_->open(url_.c_str());
        now = millis();
      }
      // A stream too slow to reach the target in time plays with what it has.
      if (count_ && uint32_t(now - began) > (first ? 3000u : 10000u)) break;
      output_->silence();
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (!first) {
      ++underruns;
      logOut.printf("RADIO_REBUFFER waited=%lu ms buffered=%u\n", (unsigned long)(millis() - began), unsigned(count_));
    }
    return true;
  }

 public:
  uint32_t underruns = 0, received = 0;  // times the ring ran dry, bytes taken from the network
  StreamBuffer(AudioFileSource *source, DacOutput *output, const String &url)
      : source_(source), output_(output), url_(url) {
    ring_.begin();
    capacity_ = ring_.size();
  }
  ~StreamBuffer() override = default;
  bool valid() const { return capacity_ != 0; }
  size_t buffered() const { return count_; }
  size_t capacity() const { return capacity_; }
  uint32_t read(void *data, uint32_t len) override {
    fill();
    if (!count_ && !wait()) return 0;
    const size_t n = min(size_t(len), count_);
    const size_t first = min(n, capacity_ - tail_);
    ring_.read(tail_, static_cast<uint8_t *>(data), first);
    if (n > first) ring_.read(0, static_cast<uint8_t *>(data) + first, n - first);
    tail_ = (tail_ + n) % capacity_;
    count_ -= n;
    position_ += n;
    return n;
  }
  bool loop() override {
    fill();
    return true;
  }
  bool close() override { return source_->close(); }
  bool isOpen() override { return source_->isOpen(); }
  uint32_t getSize() override { return source_->getSize(); }
  uint32_t getPos() override { return position_; }
};
void sendSilence(void *output) { static_cast<DacOutput *>(output)->silence(); }
// What the stream source reports (disconnects, reconnects), for the serial log.
void onStreamStatus(void *, int code, const char *message) {
  logOut.printf("RADIO_STREAM status=%d %s\n", code, message);
}
// The 8-bit DAC and the small amplifier are far quieter than the full-swing square wave of
// the alarm tones, so the radio gets up to 2x gain. At 3x, BBC peaks hit full scale (clipping).
int32_t gainFor(int volume) {
  return soundCalibration::gainQ8(constrain(volume,0,100),soundCalibration::gainPercent());
}
void onMetadata(void *, const char *type, bool, const char *text) {
  if (strcmp(type, "StreamTitle")) return;
  Lock lock;
  strlcpy(current.title, text, sizeof(current.title));
  // Control bytes in a stream title (some stations send them) went into /api/radio as they
  // were: ArduinoJson only escapes \b \f \n \r \t, so the reply was not valid JSON.
  for (char *p = current.title; *p; ++p)
    if (uint8_t(*p) < 0x20) *p = ' ';
  touch();
}
bool wantsAac(const Station &s) {
  if (s.codec != AUTO) return s.codec == AAC;
  String url = s.url;
  url.toLowerCase();
  return url.indexOf("aac") >= 0;
}
// One block shared by the MP3 and AAC decoders (only one runs at a time). With the radio
// module on it is reserved at boot and kept: taking ~30 KB later, once TLS fetches have
// fragmented the heap, failed. With the module off nothing is held; an alarm that rings with
// a station takes the block if it can and the worker gives it back when it exits.
int arenaBytes() { return max(AudioGeneratorMP3::preAllocSize(), AudioGeneratorAAC::preAllocSize()); }
void *arena = nullptr;
bool keepArena = false;
bool ensureArena() {
  Lock lock;
  if (!arena) arena = malloc(arenaBytes());
  return arena != nullptr;
}
Error errorFor(const String &reason) {
  if (reason == "https" || reason == "tls") return HTTPS;  // TLS handshake / certificate failed
  if (reason == "memory") return MEMORY;
  if (reason == "format" || reason == "encrypted") return FORMAT;
  if (reason == "playlist" || reason == "large" || reason == "empty") return PLAYLIST;
  return CONNECT;
}

// Resolves .m3u / .pls (one level; an entry may itself be HLS). Sets hls for .m3u8 / HLS.
bool resolveUrl(String &url, bool &isHls, Error &error) {
  isHls = hls::endsWith(url, ".m3u8");
  if (isHls) return true;
  if (!hls::endsWith(url, ".m3u") && !hls::endsWith(url, ".pls")) return true;
  String body, reason;
  if (!hls::fetchText(url, body, 8192, reason)) {
    error = errorFor(reason);
    logOut.printf("RADIO_PLAYLIST_FAILED %s\n", reason.c_str());
    return false;
  }
  if (body.indexOf("#EXT-X-") >= 0) {  // an HLS playlist served as .m3u
    isHls = true;
    return true;
  }
  const String entry = hls::firstEntry(url, body);
  logOut.printf("RADIO_PLAYLIST entry=%s\n", entry.c_str());
  if (entry.isEmpty()) { error = PLAYLIST; return false; }
  url = entry;
  isHls = hls::endsWith(url, ".m3u8");
  return true;
}

// Plays until the stream ends or another command arrives. Returns the command to run next.
// "http://host:port/path" -> "host".
void hostOf(const char *url, char *out, size_t size) {
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  size_t n = 0;
  while (p[n] && p[n] != '/' && p[n] != ':' && n + 1 < size) ++n;
  memcpy(out, p, n);
  out[n] = 0;
}
// Plays until the stream ends or another command arrives. Returns the command to run next.
Command playStation(Command command) {
  Station s;
  if (!store::find(command.category, command.id, s)) {
    Lock lock;
    current.state = State::Error;
    current.error = MISSING;
    touch();
    return STOPPED;
  }
  {
    Lock lock;
    current.file = current.paused = false;
    current.title[0] = 0;
    current.alarm = command.alarm;
    current.buffered = current.capacity = current.bytesPerSecond = current.rate = 0;
  }
  if (command.volume >= 0) liveVolume = command.volume;
  cancelRequested = false;
  setState(State::Connecting);
  String url = s.url;
  bool isHls = false;
  Error resolveError = NONE;
  if (!resolveUrl(url, isHls, resolveError)) {
    setState(State::Error, resolveError);
    return STOPPED;
  }
  {
    Lock lock;
    current.hls = isHls;
  }
  bool aac = wantsAac(s);
  for (int attempt = 0; attempt < 2; ++attempt) {
    // Byte-addressable heap (what malloc hands out); ESP.getMaxAllocHeap() also counts IRAM
    // that only takes 32-bit words, so it looked larger than any buffer that could be had.
    // After the decoder block the rest needs about 30 KB: task stacks, the ring, I2S buffers.
    // The data worker ends itself when the radio pauses fetches (its 16 KB stack comes back a
    // moment later, after a fetch in progress finishes): allow up to 20 s for the memory.
    // The 16 KB stream ring goes to executable IRAM when a block is free there (radio_ring.h);
    // then ordinary memory only needs the DAC buffers (6 x 1 KB), the HTTP client and TCP
    // buffers, in small pieces. After hours of fetches the heap is in pieces of a few KB, and
    // asking for 30 KB / 9 KB regardless refused stations that would have played. An HLS
    // stream also starts its downloader task (its stack is one block).
    // An HTTPS station also needs its TLS session: ~40 KB at the handshake, then ~25 KB with a
    // 16 KB receive buffer in one piece.
    const bool secure = url.startsWith("https://");
    auto enough = [isHls, secure] {
      const bool ringInIram = heap_caps_get_largest_free_block(MALLOC_CAP_EXEC | MALLOC_CAP_32BIT) >= 16384;
      const size_t usable = heap_caps_get_free_size(MALLOC_CAP_8BIT);
      const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
      if (secure) return usable >= (ringInIram ? 54000u : 62000u) && largest >= 24000u;
      return usable >= (ringInIram ? 28000u : 36000u) && largest >= (isHls || !ringInIram ? 9000u : 6144u);
    };
    for (int wait = 0; wait < 100 && !cancelRequested && (!arena || !enough()); ++wait) {
      ensureArena();
      vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (cancelRequested) {
      Command next;
      if (xQueueReceive(commands, &next, 0) == pdTRUE) return next;
      return STOPPED;
    }
    if (!ensureArena() || !enough()) {
      logOut.printf("RADIO_LOW_MEMORY usable=%u largest=%u arena=%d arenaBytes=%d iramFree=%u iramLargest=%u\n",
                    unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                    unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)), arena != nullptr, arenaBytes(),
                    unsigned(heap_caps_get_free_size(MALLOC_CAP_EXEC | MALLOC_CAP_32BIT)),
                    unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_EXEC | MALLOC_CAP_32BIT)));
      setState(State::Error, MEMORY);
      return STOPPED;
    }
    logOut.printf("RADIO_CONNECT station=%u hls=%d usable=%u largest=%u url=%s\n", unsigned(command.id), isHls,
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                  unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)), url.c_str());
    auto *output = new (std::nothrow) DacOutput();
    if (!output) { setState(State::Error, MEMORY); return STOPPED; }
    // Source: HLS ring (filled by its own downloader task) or ICY stream + ring.
    AudioFileSource *source = nullptr, *input = nullptr;
    hls::Source *segments = nullptr;
    AudioFileSourceICYStream *icy = nullptr;
    StreamBuffer *direct = nullptr;
    if (isHls) {
      segments = new (std::nothrow) hls::Source(&cancelRequested);
      if (!segments) { delete output; setState(State::Error, MEMORY); return STOPPED; }
      segments->onWait(sendSilence, output);
      if (!segments->open(url.c_str())) {
        const Error e = cancelRequested ? NONE : errorFor(segments->error());
        logOut.printf("RADIO_HLS_OPEN_FAILED %s\n", segments->error().c_str());
        delete segments;
        delete output;
        Command next;
        if (cancelRequested && xQueueReceive(commands, &next, 0) == pdTRUE) return next;
        setState(State::Error, e);
        return STOPPED;
      }
      aac = segments->format() == hls::ADTS_AAC;
      source = input = segments;
    } else {
      icy = new (std::nothrow) AudioFileSourceICYStream();
      if (!icy) { delete output; setState(State::Error, MEMORY); return STOPPED; }
      icy->RegisterMetadataCB(onMetadata, nullptr);
      icy->RegisterStatusCB(onStreamStatus, nullptr);
      icy->SetReconnect(3, 500);
      if (!icy->open(url.c_str())) {
        delete icy;
        delete output;
        // An https:// address (or a redirect to one) that fails is usually the TLS handshake.
        setState(State::Error, url.startsWith("https://") ? HTTPS : CONNECT);
        logOut.printf("RADIO_CONNECT_FAILED usable=%u largest=%u\n", unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                      unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
        return STOPPED;
      }
      source = icy;
      logOut.printf("RADIO_STREAM open size=%ld\n", long(int32_t(icy->getSize())));
      direct = new (std::nothrow) StreamBuffer(icy, output, url);
      if (direct && !direct->valid()) {
        delete direct;
        direct = nullptr;
      }
      input = direct;
    }
    {
      Lock lock;
      current.codec = aac ? AAC : MP3;
    }
    AudioGenerator *decoder = aac ? static_cast<AudioGenerator *>(new (std::nothrow) AudioGeneratorAAC(arena, arenaBytes()))
                                  : static_cast<AudioGenerator *>(new (std::nothrow) AudioGeneratorMP3(arena, arenaBytes()));
    auto cleanup = [&] {
      delete decoder;
      delete output;
      if (input != source) delete input;
      delete source;
    };
    if (!input || !output || !decoder) {
      cleanup();
      setState(State::Error, MEMORY);
      return STOPPED;
    }
    if (releaseHook) releaseHook();
    output->gain = gainFor(liveVolume);
    const bool started = output->begin() && decoder->begin(input, output);
    if (started) setState(State::Playing);
    logOut.printf("RADIO_%s codec=%s ring=%u usable=%u largest=%u\n", started ? "PLAYING" : "DECODER_FAILED",
                  aac ? "aac" : "mp3", unsigned(segments ? segments->capacity() : direct->capacity()),
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                  unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    Command next = STOPPED;
    bool interrupted = false, silent = false;
    const uint32_t startedAt = millis();
    uint32_t reportAt = startedAt + 3000, reportFrames = 0, reportIn = 0, reportUsed = 0, shownAt = startedAt;
    uint32_t rateUsed = 0, rateAt = startedAt, bytesPerSecond = 0;
    uint32_t lowMemorySince = 0, memoryAt = startedAt;
    bool memoryStopped = false;
    // While decoding, run above the loop task (same core): a screen redraw must not keep the
    // decoder away long enough for the 64 ms of DMA buffers to run dry. Every pass below
    // still sleeps a tick, and the sources only wait with delays, so the screen keeps going.
    vTaskPrioritySet(nullptr, 2);
    while (started && decoder->isRunning()) {
      output->gain = gainFor(liveVolume);
      if (uint32_t(millis() - shownAt) >= 500) {  // ring level for the radio page and the web
        shownAt = millis();
        if (uint32_t(shownAt - rateAt) >= 3000) {
          const uint32_t used = input->getPos();
          bytesPerSecond = (used - rateUsed) * 1000 / (shownAt - rateAt);
          rateUsed = used;
          rateAt = shownAt;
        }
        Lock lock;
        current.buffered = segments ? segments->buffered() : direct->buffered();
        current.capacity = segments ? segments->capacity() : direct->capacity();
        current.bytesPerSecond = bytesPerSecond;
        current.rate = output->rate();
      }
      if (int32_t(millis() - reportAt) >= 0) {
        // Once every 3 s: samples/s reaching the DAC, loudest sample, ring level, times it ran
        // dry, bytes/s arriving from the network (in) and bytes/s the decoder took (used),
        // Wi-Fi signal, heap malloc can hand out and its largest block. in below used for
        // long stretches means the network delivers less than the stream's bitrate.
        const uint32_t in = segments ? segments->received() : direct->received;
        const uint32_t used = input->getPos();
        PERF_LOG("RADIO_STAT rate=%u ch=%u frames/s=%lu peak=%ld buffered=%u rebuffers=%lu in=%lu used=%lu "
                      "gap=%lu late=%lu rssi=%d gain=%ld limited=%lu usable=%u largest=%u stack=%u\n",
                      unsigned(output->rate()), unsigned(output->channelCount()),
                      (unsigned long)((output->frames - reportFrames) / 3), long(output->peak),
                      unsigned(segments ? segments->buffered() : direct->buffered()),
                      (unsigned long)(segments ? segments->underruns() : direct->underruns),
                      (unsigned long)((in - reportIn) / 3), (unsigned long)((used - reportUsed) / 3),
                      (unsigned long)(output->maxGap / 1000), (unsigned long)output->late, int(WiFi.RSSI()), long(output->gain), (unsigned long)output->limited,
                      unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                      unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)),
                      unsigned(uxTaskGetStackHighWaterMark(nullptr)));
        reportIn = in;
        reportUsed = used;
        {
          Lock lock;
          diagFramesPerSecond = (output->frames - reportFrames) / 3;
          diagPeak = output->peak;
        }
        reportFrames = output->frames;
        output->peak = 0;
        output->limited = 0;
        output->maxGap = output->late = 0;
        reportAt += 3000;
      }
      // A decoder that has not produced one sample in 8 s is reading the wrong format
      // (the AAC decoder happily scans an MP3 stream forever).
      if (!output->frames && uint32_t(millis() - startedAt) > 8000) { silent = true; break; }
      if (uint32_t(millis() - memoryAt) >= 500) {  // the heap totals take the heap locks: not every pass
        memoryAt = millis();
        const uint32_t freeBytes = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        if (freeBytes < 2048) {
          if (!lowMemorySince) lowMemorySince = millis();
          else if (uint32_t(millis() - lowMemorySince) >= 5000) {
            memoryStopped = true;
            logOut.printf("RADIO_MEMORY_STOP usable=%u largest=%u\n", unsigned(freeBytes),
                          unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
            break;
          }
        } else lowMemorySince = 0;
      }
      const int64_t passAt = esp_timer_get_time();
      if (!decoder->loop()) break;
      // One pass that took longer than the DMA buffers hold: the decoder or a read inside
      // it waited (the cause of an AUDIO_LATE that follows). in / buffered show the stream.
      const uint32_t passMs = uint32_t((esp_timer_get_time() - passAt) / 1000);
      if (passMs > 50)
        PERF_LOG("RADIO_SLOW_PASS ms=%lu buffered=%u\n", (unsigned long)passMs,
                      unsigned(segments ? segments->buffered() : direct->buffered()));
      if (xQueueReceive(commands, &next, 0) == pdTRUE) { interrupted = true; break; }
      // DMA full: 4 ms of its 64 ms can play before the next pass. Otherwise (waiting for
      // data) look again next tick.
      vTaskDelay(output->takeFull() ? pdMS_TO_TICKS(4) : 1);
    }
    vTaskPrioritySet(nullptr, 1);
    // A command that arrived while a blocking read was waiting ended the decoder above.
    if (!interrupted && xQueueReceive(commands, &next, 0) == pdTRUE) interrupted = true;
    const uint32_t frames = output->frames;
    decoder->stop();
    output->stop();
    cleanup();
    if (restoreHook) restoreHook();
    if (interrupted) return next;
    if (memoryStopped) { setState(State::Error, MEMORY); return STOPPED; }
    if (!started) {
      setState(State::Error, MEMORY);
      return STOPPED;
    }
    // AUTO (non-HLS): a stream that never produced a second of audio is retried once with the
    // other decoder. HLS knows its format from the container.
    const bool decoded = frames > 44100;
    logOut.printf("RADIO_STOPPED frames=%lu silent=%d\n", (unsigned long)frames, silent);
    if (!decoded && !isHls && s.codec == AUTO && attempt == 0) { aac = !aac; continue; }
    setState(State::Error, decoded ? ENDED : FORMAT);
    return STOPPED;
  }
  return STOPPED;
}
// An MP3 file on the SD card, read as it plays. The card has one open-file slot (sd_card.h): the
// file stays open, and is closed when another user borrows the slot (then opened again and
// sought to the same place at the next read). Pause feeds the DAC mid-scale silence.
class CardSource;
CardSource *activeSource = nullptr;
class CardSource : public AudioFileSource {
 public:
  ~CardSource() override { close(); }
  bool open(const char *path) override {
    strlcpy(path_, path, sizeof(path_));
    sdcard::Lock lock;
    sdcard::borrow();
    File f = sdcard::fs().open(path_);
    if (!f) return false;
    size_ = f.size();
    pos_ = 0;
    // An ID3v2 tag (title, often a cover picture of a few hundred KB) comes first. The decoder
    // does not know it and would search it byte by byte for audio: start after it.
    uint8_t head[10];
    if (f.read(head, sizeof(head)) == sizeof(head) && !memcmp(head, "ID3", 3) &&
        !((head[6] | head[7] | head[8] | head[9]) & 0x80)) {
      const uint32_t tag = uint32_t(head[6]) << 21 | uint32_t(head[7]) << 14 | uint32_t(head[8]) << 7 | head[9];
      const uint32_t skip = 10 + tag + ((head[5] & 0x10) ? 10 : 0);  // + footer
      if (skip < size_) pos_ = skip;
      logOut.printf("MUSIC_ID3 skip=%u\n", unsigned(pos_));
    }
    open_ = true;
    f.close();
    return true;
  }
  uint32_t read(void *data, uint32_t len) override {
    if (!open_ || pos_ >= size_) return 0;
    const uint32_t began = micros();
    sdcard::Lock lock;
    if (!file_) {  // first read, or another user had the slot meanwhile
      file_ = sdcard::fs().open(path_);
      if (!file_ || !file_.seek(pos_)) {
        file_.close();
        ++failures;
        logOut.printf("MUSIC_READ_FAILED at=%u\n", unsigned(pos_));
        return 0;  // card gone: the decoder ends
      }
      ++opens;
      activeSource = this;
      sdcard::release = [] { if (activeSource) activeSource->closeFile(); };
    }
    const uint32_t n = file_.read(static_cast<uint8_t *>(data), len);
    pos_ += n;
    ++reads;
    readMicros += micros() - began;
    return n;
  }
  void closeFile() { if (file_) file_.close(); }
  uint32_t reads = 0, failures = 0, readMicros = 0, opens = 0;  // for MUSIC_STAT
  bool seek(int32_t pos, int dir) override {
    const int32_t at = dir == SEEK_SET ? pos : dir == SEEK_CUR ? int32_t(pos_) + pos : int32_t(size_) + pos;
    sdcard::Lock lock;
    pos_ = uint32_t(constrain(at, int32_t(0), int32_t(size_)));
    if (file_ && !file_.seek(pos_)) file_.close();
    return true;
  }
  bool close() override {
    sdcard::Lock lock;
    closeFile();
    if (activeSource == this) { activeSource = nullptr; sdcard::release = nullptr; }
    open_ = false;
    return true;
  }
  bool isOpen() override { return open_; }
  uint32_t getSize() override { return size_; }
  uint32_t getPos() override { return pos_; }

 private:
  char path_[sdcard::MAX_PATH + 1] = "";
  File file_;
  uint32_t size_ = 0, pos_ = 0;
  bool open_ = false;
};
Command playCardFile(Command) {
  char path[sizeof(filePath)];
  uint32_t startAt, startSecond;
  {
    Lock lock;
    strlcpy(path, filePath, sizeof(path));
    startAt = fileStart;
    startSecond = fileStartSecond;
    current.file = true;
    current.paused = false;
    current.alarm = current.hls = false;
    current.title[0] = 0;
    current.elapsed = current.duration = 0;
    current.codec = MP3;
    current.buffered = current.capacity = current.bytesPerSecond = current.rate = 0;
  }
  pausedFile = false;
  cancelRequested = false;
  setState(State::Connecting);
  // As for a station: main.cpp pauses the data fetches while a file plays, and the data
  // worker's 16 KB stack comes back once a fetch in progress has finished (up to ~20 s).
  // Besides the decoder block a file needs the DAC buffers (6 x 1 KB) and a few small objects:
  // no network buffers and no ring.
  auto enough = [] {
    return heap_caps_get_free_size(MALLOC_CAP_8BIT) >= 20000 && heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) >= 4096;
  };
  logOut.printf("MUSIC_PREPARE usable=%u largest=%u arena=%d\n", unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)), arena != nullptr);
  for (int wait = 0; wait < 100 && !cancelRequested && (!arena || !enough()); ++wait) {
    ensureArena();
    vTaskDelay(pdMS_TO_TICKS(200));
  }
  if (cancelRequested) {
    logOut.println("MUSIC_CANCELLED");
    Command next;
    if (xQueueReceive(commands, &next, 0) == pdTRUE) return next;
    return STOPPED;
  }
  if (!ensureArena() || !enough()) {
    logOut.printf("MUSIC_LOW_MEMORY usable=%u largest=%u arena=%d arenaBytes=%d\n", unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                  unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)), arena != nullptr, arenaBytes());
    setState(State::Error, MEMORY);
    return STOPPED;
  }
  auto *source = new (std::nothrow) CardSource();
  auto *output = new (std::nothrow) DacOutput();
  auto *decoder = new (std::nothrow) AudioGeneratorMP3(arena, arenaBytes());
  auto cleanup = [&] { delete decoder; delete output; if (source) source->close(); delete source; };
  if (!source || !output || !decoder) { logOut.println("MUSIC_NO_MEMORY"); cleanup(); setState(State::Error, MEMORY); return STOPPED; }
  if (!source->open(path)) { logOut.printf("MUSIC_OPEN_FAILED %s\n", path); cleanup(); setState(State::Error, MISSING); return STOPPED; }
  const uint32_t size = source->getSize();
  if (startAt > source->getPos() && startAt < size) source->seek(int32_t(startAt), SEEK_SET);  // resume
  else startSecond = 0;
  if (releaseHook) releaseHook();
  output->gain = gainFor(liveVolume);
  const bool started = output->begin() && decoder->begin(source, output);
  if (started) setState(State::Playing);
  logOut.printf("MUSIC_%s bytes=%u usable=%u largest=%u path=%s\n", started ? "PLAYING" : "DECODER_FAILED", unsigned(size),
                unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)), unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)), path);
  Command next = STOPPED;
  bool interrupted = false, wasPaused = false;
  uint32_t shownAt = millis(), reportAt = millis() + 3000, reportFrames = 0;
  vTaskPrioritySet(nullptr, 2);
  while (started && decoder->isRunning()) {
    output->gain = gainFor(liveVolume);
    if (uint32_t(millis() - shownAt) >= 500) {
      shownAt = millis();
      const uint32_t rate = output->rate(), seconds = startSecond + (rate ? output->frames / rate : 0), used = source->getPos();
      Lock lock;
      current.elapsed = seconds;
      current.filePosition = used;
      current.duration = used > 4096 && seconds ? uint32_t(uint64_t(seconds) * size / used) : 0;
      current.rate = rate;
      current.paused = pausedFile;
    }
    if (int32_t(millis() - reportAt) >= 0) {
      // Every 3 s: samples/s reaching the DAC, card reads per second and the time they take
      // (ms per second of audio), least free stack of this task, heap.
      PERF_LOG("MUSIC_STAT frames/s=%lu gap=%lu late=%lu reads=%lu readms=%lu opens=%lu failed=%lu stack=%u usable=%u largest=%u\n",
                    (unsigned long)((output->frames - reportFrames) / 3), (unsigned long)(output->maxGap / 1000),
                    (unsigned long)output->late, (unsigned long)(source->reads / 3),
                    (unsigned long)(source->readMicros / 3000), (unsigned long)source->opens, (unsigned long)source->failures,
                    unsigned(uxTaskGetStackHighWaterMark(nullptr)), unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                    unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
      reportFrames = output->frames;
      output->maxGap = output->late = 0;
      source->reads = source->readMicros = source->opens = 0;
      reportAt += 3000;
    }
    if (pausedFile) {
      if (!wasPaused) { output->silence(); wasPaused = true; }
      output->restartGaps();
      if (xQueueReceive(commands, &next, pdMS_TO_TICKS(50)) == pdTRUE) { interrupted = true; break; }
      continue;
    }
    wasPaused = false;
    if (!decoder->loop()) break;
    if (xQueueReceive(commands, &next, 0) == pdTRUE) { interrupted = true; break; }
    vTaskDelay(output->takeFull() ? pdMS_TO_TICKS(4) : 1);  // as for a station
  }
  vTaskPrioritySet(nullptr, 1);
  if (!interrupted && xQueueReceive(commands, &next, 0) == pdTRUE) interrupted = true;
  const uint32_t frames = output->frames;
  decoder->stop();
  output->stop();
  cleanup();
  if (restoreHook) restoreHook();
  logOut.printf("MUSIC_STOPPED frames=%lu interrupted=%d\n", (unsigned long)frames, interrupted);
  if (interrupted) return next;
  if (!started || !frames) { setState(State::Error, FORMAT); return STOPPED; }
  {
    Lock lock;
    ++current.ended;  // music.h moves on to the next file
    current.paused = false;
  }
  setState(State::Stopped);
  return STOPPED;
}
// Stations decode on core 1, above the loop task (priority 2). On core 0 an MP3 station
// crackled: the decoder there shares the core with Wi-Fi (priority 23) and lwIP (18), whose
// bursts during downloads held it back past the 46 ms of DMA buffers. Files from the SD card
// decode on core 0 (no network traffic competing), so the loop keeps core 1 while they play.
// A worker given a command for the other core puts it back and ends; service() (main loop)
// then starts one on the right core.
int coreFor(int8_t type) { return type == PLAY_FILE ? 0 : 1; }
void run(void *) {
  for (;;) {
    Command command;
    bool handoff = false;
    const bool received = xQueueReceive(commands, &command, pdMS_TO_TICKS(200)) == pdTRUE;
    if (received) {
      while (command.type == PLAY || command.type == PLAY_FILE) {
        if (coreFor(command.type) != xPortGetCoreID()) {
          xQueueSendToFront(commands, &command, 0);
          handoff = true;
          break;
        }
        command = command.type == PLAY ? playStation(command) : playCardFile(command);
      }
    }
    if (handoff) {  // the next worker takes the decoder block as it is
      {
        Lock lock;
        worker = nullptr;
      }
      vTaskDelete(nullptr);
    }
    if (received) {
      Lock lock;
      if (current.state != State::Error) current.state = State::Stopped;
      current.hls = false;
      current.alarm = false;
      current.title[0] = 0;
      current.buffered = current.capacity = current.bytesPerSecond = current.rate = 0;
      touch();
    }
    // Exit when idle so the 12 KB stack is only held while a stream plays. The mutex must
    // be released before the task deletes itself.
    bool idle = false;
    {
      Lock lock;
      if (!uxQueueMessagesWaiting(commands)) {
        if (!keepArena) {  // the decoders are gone by now
          free(arena);
          arena = nullptr;
        }
        worker = nullptr;
        idle = true;
      }
    }
    if (idle) vTaskDelete(nullptr);
  }
}
// Main loop: a command left by a worker that handed over (or one whose task could not be
// created for lack of memory) gets a worker on its core. The old task's stack is freed by the
// idle task shortly after it ends, so a failed attempt is simply tried again next time.
void serviceQueue() {
  Lock lock;
  if (worker || !commands) return;
  Command next;
  if (xQueuePeek(commands, &next, 0) != pdTRUE || (next.type != PLAY && next.type != PLAY_FILE)) return;
  if (xTaskCreatePinnedToCore(run, "radio", 12288, nullptr, 1, &worker, coreFor(next.type)) != pdPASS) worker = nullptr;
}
void send(Command command) {
  Lock lock;
  if (!commands) return;
  if (xQueueSend(commands, &command, 0) != pdTRUE) {
    xQueueReset(commands);
    xQueueSend(commands, &command, 0);
  }
  cancelRequested = true;
  if (!worker && (command.type == PLAY || command.type == PLAY_FILE)) {
    // At the loop task's priority, on the core coreFor() picks.
    if (xTaskCreatePinnedToCore(run, "radio", 12288, nullptr, 1, &worker, coreFor(command.type)) != pdPASS) {
      worker = nullptr;
      xQueueReset(commands);
      current.state = State::Error;
      current.error = MEMORY;
      touch();
      logOut.println("RADIO_TASK_FAILED");
    }
  }
}

// v1.8 kept converted station icons in /ri; the feature is gone.
void removeIconFiles() {
  struct stat info;  // LittleFS.open() / exists() of a missing path log an error
  if (stat("/littlefs/ri", &info) != 0) return;
  File dir = LittleFS.open("/ri");
  if (!dir || !dir.isDirectory()) return;
  String paths[24];
  int n = 0;
  for (File f = dir.openNextFile(); f && n < 24; f = dir.openNextFile()) paths[n++] = String("/ri/") + f.name();
  dir.close();
  for (int i = 0; i < n; ++i) LittleFS.remove(paths[i]);
  LittleFS.rmdir("/ri");
}

// Copies a station into the status (the lock is held).
void showStation(const Station &st, uint8_t context) {
  current.context = context;
  current.category = st.category;
  current.id = st.id;
  current.favorite = st.flags & store::FAVORITE;
  strlcpy(current.name, st.name, sizeof(current.name));
  hostOf(st.url, current.host, sizeof(current.host));
}
// Position of the current station in its list, and the list's length.
void locate() {
  uint8_t context, category;
  uint16_t id;
  {
    Lock lock;
    context = current.context;
    category = current.category;
    id = current.id;
  }
  const int position = id ? store::positionOf(context, category, id) : -1;
  const int total = store::count(context);
  Lock lock;
  current.position = position;
  current.total = total;
}
}  // namespace

void begin(Hook releaseSpeaker, Hook restoreSpeaker, bool keep, const char *defaultCategory,
           const char *englishCategory, const char *chineseCategory) {
  AudioFileSourceHTTPStream::caBundle = certBundle;  // https:// stations
  keepArena = keep;
  releaseHook = releaseSpeaker;
  restoreHook = restoreSpeaker;
  mutex = xSemaphoreCreateMutex();
  commands = xQueueCreate(4, sizeof(Command));
  const bool fs = store::begin(defaultCategory, englishCategory, chineseCategory);
  if (fs) removeIconFiles();
  liveVolume = store::volume();
  // The station shown before anything plays: the last one played, else the first one stored.
  const store::Last last = store::last();
  Station st;
  uint8_t context = last.context;
  bool found = last.id && store::find(last.category, last.id, st);
  if (!found) {
    Category first[store::MAX_CATEGORIES];
    if (store::categories(first) > 0 && store::at(first[0].id, 0, st)) {
      found = true;
      context = first[0].id;
    }
  }
  if (found) {
    Lock lock;
    showStation(st, context);
  }
  locate();
  if (keep) ensureArena();  // at boot the heap is still in one piece
  logOut.printf("RADIO_READY fs=%d arena=%d reserved=%d heap=%u\n", fs, arenaBytes(), arena != nullptr,
                ESP.getFreeHeap());
}
void reserve(bool keep) {
  bool take = false;
  {
    Lock lock;
    if (keepArena == keep) return;
    keepArena = keep;
    if (keep) take = true;
    else if (!worker) {  // a running worker frees it when it exits
      free(arena);
      arena = nullptr;
    }
  }
  if (take) ensureArena();
  logOut.printf("RADIO_ARENA keep=%d held=%d heap=%u\n", keep, arena != nullptr, ESP.getFreeHeap());
}
bool reserved() { Lock lock; return arena != nullptr; }
uint32_t stackFree() {
  Lock lock;
  return worker ? uxTaskGetStackHighWaterMark(worker) : 0;
}
int volume() { return liveVolume; }
void setVolume(int value, bool persistValue) {
  value = constrain(value, 0, 100);
  if (!persistValue && value == liveVolume) return;
  liveVolume = value;
  if (persistValue) store::setVolume(value);
  touch();
}
bool streamFor(const String &url, String &stream, bool &hls, String &error) {
  stream = url;
  hls = hls::endsWith(url, ".m3u8");
  if (hls || (!hls::endsWith(url, ".m3u") && !hls::endsWith(url, ".pls"))) return true;
  // The fetch needs a few KB: not while the device plays (about 12 KB free then).
  if (heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 16384) { error = "Device busy"; return false; }
  String body;
  if (!hls::fetchText(url, body, 8192, error)) return false;
  if (body.indexOf("#EXT-X-") >= 0) {  // an HLS playlist served as .m3u
    hls = true;
    return true;
  }
  stream = hls::firstEntry(url, body);
  if (stream.isEmpty()) { error = "playlist"; return false; }
  hls = hls::endsWith(stream, ".m3u8");
  return true;
}

void play(uint8_t context, uint8_t category, uint16_t id, bool alarm, int level) {
  Station st;
  if (!store::find(category, id, st)) return;
  if (context != FAVORITES || !(st.flags & store::FAVORITE)) context = category;
  if (!alarm) store::setLast(store::Last(context, category, id));
  {
    Lock lock;
    showStation(st, context);
    current.state = State::Connecting;
    current.error = NONE;
    current.alarm = alarm;
    current.title[0] = 0;
    touch();
  }
  locate();
  send({PLAY, context, category, id, alarm, int16_t(level)});
}
bool playAt(uint8_t context, int position) {
  Station st;
  if (!store::at(context, position, st)) return false;
  play(context, st.category, st.id);
  return true;
}
void stop() {
  {
    Lock lock;
    // Reported as stopped at once, so callers that stop on every loop send one command.
    const bool wasActive = current.state == State::Connecting || current.state == State::Playing;
    current.state = State::Stopped;
    current.error = NONE;
    current.alarm = false;
    touch();
    if (!worker || !wasActive) return;
  }
  send(STOPPED);
}
void playFile(const char *path, const char *display, uint32_t startAt, uint32_t startSecond) {
  {
    Lock lock;
    strlcpy(filePath, path, sizeof(filePath));
    fileStart = startAt;
    fileStartSecond = startSecond;
    current.elapsed = startSecond;
    current.filePosition = startAt;
    strlcpy(current.track, display, sizeof(current.track));
    // Cut at a character boundary (the name may be longer than the field).
    for (size_t n = strlen(current.track); n && (uint8_t(current.track[n - 1]) & 0x80);) {
      size_t k = n - 1;
      while (k && (uint8_t(current.track[k]) & 0xc0) == 0x80) --k;
      const uint8_t lead = current.track[k];
      const size_t want = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
      if (n - k < want) current.track[k] = 0;
      break;
    }
    current.file = true;
    current.paused = false;
    current.state = State::Connecting;
    current.error = NONE;
    touch();
  }
  pausedFile = false;
  send({PLAY_FILE, 0, 0, 0, false, -1});
}
void service() { serviceQueue(); }
void pause(bool on) {
  Lock lock;
  if (!current.file) return;
  pausedFile = on;
  current.paused = on;
  touch();
}
void toggle() {
  if (active()) { stop(); return; }
  const Status s = status();
  if (s.id) play(s.context, s.category, s.id);
  else playAt(s.context, 0);
}
void step(int direction) {
  const Status s = status();
  const int total = store::count(s.context);
  if (!total) return;
  const int from = s.position >= 0 ? s.position : (direction > 0 ? -1 : 0);
  playAt(s.context, ((from + direction) % total + total) % total);
}
bool active() {
  Lock lock;
  return current.state == State::Connecting || current.state == State::Playing;
}
Status status() { Lock lock; return current; }
uint32_t revision() { return changes; }
void listChanged() {
  Status s = status();
  Station st;
  if (s.id && store::find(s.category, s.id, st)) {
    Lock lock;
    uint8_t context = current.context;
    if (context == FAVORITES && !(st.flags & store::FAVORITE)) context = st.category;
    showStation(st, context);
  } else if (s.id) {
    // The station was moved to another category or deleted: look for it everywhere.
    Category list[store::MAX_CATEGORIES];
    const int n = store::categories(list);
    bool found = false;
    for (int i = 0; i < n && !found; ++i) found = store::find(list[i].id, s.id, st);
    Lock lock;
    if (found) showStation(st, current.context == FAVORITES ? FAVORITES : st.category);
  }
  locate();
  touch();
}
void factoryReset() {
  stop();
  store::factoryReset();
}
const char *errorKey(Error error) {
  switch (error) {
    case CONNECT: return "radio.errConnect";
    case MEMORY: return "radio.errMemory";
    case ENDED: return "radio.errEnded";
    case FORMAT: return "radio.errFormat";
    case MISSING: return "radio.errMissing";
    case HTTPS: return "radio.errHttps";
    case PLAYLIST: return "radio.errPlaylist";
    default: return "radio.error";
  }
}
int levels(uint8_t *out, int max) {
  const int n = min(max, LEVELS);
  const uint8_t head = levelHead;
  for (int i = 0; i < n; ++i) out[i] = levelRing[(head + LEVELS - n + i) % LEVELS];
  return n;
}
void writeJson(JsonObject out) {
  // Not const: ArduinoJson copies a char * but keeps only the pointer of a const char *, and
  // this copy is gone before the document is serialized (name / host / title came out as
  // whatever the stack held by then: garbled text, and control bytes that broke the JSON).
  Status s = status();
  out["volume"] = liveVolume;
  out["savedVolume"] = store::volume();
  JsonObject limits = out.createNestedObject("limits");
  limits["categories"] = store::MAX_CATEGORIES;
  limits["stations"] = store::MAX_PER_CATEGORY;
  limits["name"] = NAME_BYTES - 1;
  limits["url"] = URL_BYTES - 1;
  uint32_t used, total;
  store::usage(used, total);
  JsonObject storage = out.createNestedObject("storage");
  storage["ready"] = store::ready();
  storage["used"] = used;
  storage["total"] = total;
  out["favorites"] = store::count(FAVORITES);
  JsonArray list = out.createNestedArray("categories");
  Category cats[store::MAX_CATEGORIES];
  const int n = store::categories(cats);
  for (int i = 0; i < n; ++i) {
    JsonObject c = list.createNestedObject();
    c["id"] = cats[i].id;
    c["name"] = cats[i].name;
    c["count"] = cats[i].count;
  }
  JsonObject state = out.createNestedObject("state");
  static const char *names[] = {"stopped", "connecting", "playing", "error"};
  state["state"] = names[int(s.state)];
  state["error"] = s.error == NONE ? "" : errorKey(s.error);
  state["context"] = s.context;
  state["category"] = s.category;
  state["id"] = s.id;
  state["position"] = s.position;
  state["total"] = s.total;
  state["name"] = s.name;
  state["host"] = s.host;
  state["favorite"] = s.favorite;
  state["alarm"] = s.alarm;
  state["hls"] = s.hls;
  state["codec"] = s.codec == AAC ? "aac" : "mp3";
  state["rate"] = s.rate;
  state["title"] = s.title;
  state["bufferMs"] = s.bytesPerSecond ? uint32_t(uint64_t(s.buffered) * 1000 / s.bytesPerSecond) : 0;
  state["bufferFill"] = s.capacity ? int(100 * s.buffered / s.capacity) : 0;
  {
    Lock lock;
    state["samplesPerSecond"] = diagFramesPerSecond;
    state["peak"] = diagPeak;
  }
}
}  // namespace radio
