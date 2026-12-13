#include "storage.h"

#include <Arduino.h>
#include <Preferences.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Storage {
namespace {

using namespace Hob;

constexpr const char* kNamespace = "hobber";
// Bump when a stored struct changes layout; old records are then dropped
// (settings are migrated, see loadSettings).
constexpr std::uint16_t kFormat = 1;          // tools and jobs
constexpr std::uint16_t kSettingsFormat = 2;  // 2: speeds in mm/min and rpm

// Settings as stored by firmware 0.1.0 - 0.1.2 (format 1): rates in Hz,
// homing as pulse periods in us.
struct SettingsV1 {
  float xStepsPerMm, zStepsPerMm, bStepsPerRev, cStepsPerRev, xMax, zTravel;
  std::int32_t xRapidHz, zRapidHz, bRapidHz, cRapidHz, maxRateHz, accel;
  std::int32_t homeFastUs, homeSlowUs, homeBackoffUs;
  float threadRunout, xSafeClear;
  std::int32_t threadMaxRpm;
  std::uint8_t dirInvert[kAxisCount];
  std::uint8_t invSync, invHelix, invThread;
  std::int32_t lastTool, lastJob;
};

template <typename T>
struct Record {
  std::uint16_t format;
  std::uint16_t size;
  T value;
};

Preferences g_prefs;
Settings g_settings;
Tool g_tools[kToolSlots];
Job g_jobs[kJobSlots];

void key(char* out, char prefix, int slot) { std::snprintf(out, 8, "%c%02d", prefix, slot); }

template <typename T>
bool load(const char* name, T& out, std::uint16_t format = kFormat) {
  Record<T> r;
  if (g_prefs.getBytesLength(name) != sizeof(r)) return false;
  g_prefs.getBytes(name, &r, sizeof(r));
  if (r.format != format || r.size != sizeof(T)) return false;
  out = r.value;
  return true;
}

template <typename T>
void store(const char* name, const T& value, std::uint16_t format = kFormat) {
  Record<T> r{format, static_cast<std::uint16_t>(sizeof(T)), value};
  g_prefs.putBytes(name, &r, sizeof(r));
}

float roundTo(double v, double step) { return (float)(std::round(v / step) * step); }

// Returns true if settings were found (current or migrated format).
bool loadSettings(Settings& s) {
  if (load("set", s, kSettingsFormat)) return true;
  SettingsV1 o;
  if (!load("set", o, 1)) return false;
  s = Settings{};
  s.xStepsPerMm = o.xStepsPerMm;
  s.zStepsPerMm = o.zStepsPerMm;
  s.bStepsPerRev = o.bStepsPerRev;
  s.cStepsPerRev = o.cStepsPerRev;
  s.xMax = o.xMax;
  s.zTravel = o.zTravel;
  s.xMaxFeed = roundTo(o.xRapidHz * 60.0 / o.xStepsPerMm, 1);
  s.zMaxFeed = roundTo(o.zRapidHz * 60.0 / o.zStepsPerMm, 1);
  s.bMaxRpm = roundTo(o.bRapidHz * 60.0 / o.bStepsPerRev, 1);
  s.cMaxRpm = roundTo(o.cRapidHz * 60.0 / o.cStepsPerRev, 1);
  s.maxRateHz = o.maxRateHz;
  s.accel = o.accel;
  // Old homing periods were per step; express them on X (the coarser axis).
  auto feed = [&](std::int32_t us) { return roundTo(60e6 / (std::max<std::int32_t>(us, 1) * (double)o.xStepsPerMm), 1); };
  s.homeFast = feed(o.homeFastUs);
  s.homeSlow = std::max(1.0f, feed(o.homeSlowUs));
  s.homeBackoff = feed(o.homeBackoffUs);
  s.threadRunout = o.threadRunout;
  s.xSafeClear = o.xSafeClear;
  s.threadMaxRpm = o.threadMaxRpm;
  std::memcpy(s.dirInvert, o.dirInvert, sizeof(s.dirInvert));
  s.invSync = o.invSync;
  s.invHelix = o.invHelix;
  s.invThread = o.invThread;
  s.lastTool = o.lastTool;
  s.lastJob = o.lastJob;
  store("set", s, kSettingsFormat);
  Serial.println("[NVS] settings migrated to format 2");
  return true;
}

void seedExamples() {
  // The values the existing Arduino machine was run with (gear_calculator.py).
  Tool& t = g_tools[0];
  t = Tool{};
  t.used = 1;
  t.type = ToolType::Hob;
  std::strncpy(t.name, "HOB M0.5", kNameLen);
  t.module = 0.5f;
  t.outerDia = 30.2f;
  t.leadAngle = 4.0f;
  t.starts = 1;
  t.bRpm = 200;

  Tool& c = g_tools[1];
  c = Tool{};
  c.used = 1;
  c.type = ToolType::Thread;
  std::strncpy(c.name, "THREAD 1", kNameLen);
  c.xOffset = 10.0f;

  Job& j = g_jobs[0];
  j = Job{};
  j.used = 1;
  j.type = JobType::Gear;
  std::strncpy(j.name, "SPUR Z30", kNameLen);
  j.module = 0.5f;
  j.teeth = 30;
  j.faceWidth = 12.0f;
  j.zFeed = 0.10f;
  j.zRef = -15.0f;

  Job& w = g_jobs[1];
  w = Job{};
  w.used = 1;
  w.type = JobType::Worm;
  std::strncpy(w.name, "WORM M0.5", kNameLen);
  w.module = 0.5f;
  w.pitchDia = 8.0f;
  w.length = 15.0f;
  w.passes = 8;
  w.cRpm = 30;
  w.zRef = -15.0f;

  char k[8];
  for (int i = 0; i < 2; ++i) {
    key(k, 't', i);
    store(k, g_tools[i]);
    key(k, 'j', i);
    store(k, g_jobs[i]);
  }
}

}  // namespace

void begin() {
  g_prefs.begin(kNamespace, false);
  const bool firstBoot = !g_prefs.isKey("set");
  if (!loadSettings(g_settings)) g_settings = Settings{};
  char k[8];
  for (int i = 0; i < kToolSlots; ++i) {
    key(k, 't', i);
    if (!load(k, g_tools[i])) g_tools[i] = Tool{};
    g_tools[i].name[kNameLen] = '\0';
  }
  for (int i = 0; i < kJobSlots; ++i) {
    key(k, 'j', i);
    if (!load(k, g_jobs[i])) g_jobs[i] = Job{};
    g_jobs[i].name[kNameLen] = '\0';
  }
  if (firstBoot) {
    seedExamples();
    saveSettings();
  }
}

Settings& settings() { return g_settings; }
void saveSettings() { store("set", g_settings, kSettingsFormat); }
void resetSettings() {
  const std::int32_t lastTool = g_settings.lastTool, lastJob = g_settings.lastJob;
  g_settings = Settings{};
  g_settings.lastTool = lastTool;
  g_settings.lastJob = lastJob;
  saveSettings();
}

Tool& tool(int slot) { return g_tools[slot]; }
void saveTool(int slot) {
  char k[8];
  key(k, 't', slot);
  store(k, g_tools[slot]);
}
void deleteTool(int slot) {
  g_tools[slot] = Tool{};
  char k[8];
  key(k, 't', slot);
  g_prefs.remove(k);
}

Job& job(int slot) { return g_jobs[slot]; }
void saveJob(int slot) {
  char k[8];
  key(k, 'j', slot);
  store(k, g_jobs[slot]);
}
void deleteJob(int slot) {
  g_jobs[slot] = Job{};
  char k[8];
  key(k, 'j', slot);
  g_prefs.remove(k);
}

int firstFreeTool() {
  for (int i = 0; i < kToolSlots; ++i)
    if (!g_tools[i].used) return i;
  return -1;
}
int firstFreeJob() {
  for (int i = 0; i < kJobSlots; ++i)
    if (!g_jobs[i].used) return i;
  return -1;
}

}  // namespace Storage
