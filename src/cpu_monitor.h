#pragma once
#include "serial_log.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_timer.h>
#include <freertos/task.h>
// CPU load per core and per task from FreeRTOS run-time statistics (esp_timer microseconds,
// sdkconfig: CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS). A core's load is the share of the
// interval its idle task did not run. (The earlier estimate sampled the running task at each
// tick, which misses tasks that sleep until the next tick, as the audio decoder does.)
namespace cpuMonitor {
constexpr int MAX_TASKS = 32, TOP = 8;
struct Seen { TaskHandle_t handle; uint32_t runtime; };
struct Usage { char name[configMAX_TASK_NAME_LEN]; int8_t core; float percent; };
static Seen seen[MAX_TASKS];
static int seenCount = 0;
static Usage top[TOP];
static int topCount = 0;
static TaskHandle_t idle[2];
static float load[2] = {};
static uint8_t history[30] = {}, position = 0, samples = 0;
static uint32_t sampled = 0, loggedAt = 0;
static int64_t sampledMicros = 0;
static bool available = false;

inline void begin() {
  for (int i = 0; i < 2; ++i) idle[i] = xTaskGetIdleTaskHandleForCPU(i);
  available = true;
  sampledMicros = esp_timer_get_time();
}
inline uint32_t previous(TaskHandle_t handle, bool &known) {
  for (int i = 0; i < seenCount; ++i)
    if (seen[i].handle == handle) { known = true; return seen[i].runtime; }
  known = false;
  return 0;
}
// Every 2 s (main loop). true when a new value is ready.
inline bool tick(uint32_t now) {
  if (!available || uint32_t(now - sampled) < 2000) return false;
  sampled = now;
  static TaskStatus_t tasks[MAX_TASKS];
  uint32_t total = 0;
  const UBaseType_t count = uxTaskGetSystemState(tasks, MAX_TASKS, &total);
  const int64_t micros = esp_timer_get_time();
  const float elapsed = float(micros - sampledMicros);
  sampledMicros = micros;
  if (!count || elapsed <= 0) return false;
  static Seen next[MAX_TASKS];
  int nextCount = 0;
  topCount = 0;
  for (UBaseType_t i = 0; i < count; ++i) {
    bool known = false;
    const uint32_t before = previous(tasks[i].xHandle, known);
    const uint32_t used = known ? tasks[i].ulRunTimeCounter - before : 0;  // a new task: from the next interval
    next[nextCount++] = {tasks[i].xHandle, tasks[i].ulRunTimeCounter};
    const float percent = constrain(100.0f * used / elapsed, 0.0f, 100.0f);
    for (int core = 0; core < 2; ++core)
      if (tasks[i].xHandle == idle[core] && known) load[core] = 100.0f - percent;
    if (tasks[i].xHandle == idle[0] || tasks[i].xHandle == idle[1]) continue;
    // Keep the busiest few (insertion into a short sorted list).
    int at = topCount;
    while (at > 0 && top[at - 1].percent < percent) {
      if (at < TOP) top[at] = top[at - 1];
      --at;
    }
    if (at < TOP) {
      strlcpy(top[at].name, tasks[i].pcTaskName, sizeof(top[at].name));
      top[at].core = int8_t(tasks[i].xCoreID == tskNO_AFFINITY ? -1 : tasks[i].xCoreID);
      top[at].percent = percent;
      if (topCount < TOP) ++topCount;
    }
  }
  memcpy(seen, next, sizeof(Seen) * nextCount);
  seenCount = nextCount;
  history[position] = uint8_t((load[0] + load[1]) / 2 + .5f);
  position = (position + 1) % 30;
  if (samples < 30) ++samples;
  // Serial: what keeps a core busy, at most every 10 s and only while one is above 70 %.
  if (ORIEL_PERF_LOG && (load[0] > 70 || load[1] > 70) && uint32_t(now - loggedAt) >= 10000) {
    loggedAt = now;
    logOut.printf("CPU_TASKS core0=%.0f%% core1=%.0f%%", load[0], load[1]);
    for (int i = 0; i < topCount && top[i].percent >= 0.5f; ++i)
      logOut.printf(" %s(%d)=%.1f%%", top[i].name, top[i].core, top[i].percent);
    logOut.println();
  }
  return true;
}
inline int percent() { return available && samples ? history[(position + 29) % 30] : -1; }
inline void write(JsonObject object) {
  object["available"] = available;
  object["estimated"] = false;
  object["mhz"] = getCpuFrequencyMhz();
  object["uptimeSeconds"] = uint64_t(esp_timer_get_time()) / 1000000ULL;
  object["heapFree"] = ESP.getFreeHeap();
  object["heapMinimum"] = ESP.getMinFreeHeap();
  object["heapLargest"] = ESP.getMaxAllocHeap();
  JsonArray cores = object.createNestedArray("cores");
  for (float value : load) cores.add(value);
  JsonArray values = object.createNestedArray("history");
  for (int i = 0; i < samples; ++i) values.add(history[(position + 30 - samples + i) % 30]);
  JsonArray busy = object.createNestedArray("tasks");
  for (int i = 0; i < topCount && i < 6; ++i) {
    JsonObject task = busy.createNestedObject();
    task["name"] = (const char *)top[i].name;  // static until the next tick (same loop task)
    task["core"] = top[i].core;
    task["percent"] = roundf(top[i].percent * 10) / 10;
  }
}
}  // namespace cpuMonitor
