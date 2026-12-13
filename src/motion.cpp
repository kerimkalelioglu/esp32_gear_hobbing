#include "motion.h"

#include <soc/gpio_reg.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cmath>

#include "debug_serial.h"
#include "pins.h"
#include "stepcore.h"

namespace Motion {
namespace {

using Hob::kAxisCount;

constexpr double kStartHz = 400.0;  // master rate the ramps start and end at

StepCore::Core g_core;
volatile std::uint32_t g_pendingClear = 0;
std::uint8_t g_dirInvert[kAxisCount] = {1, 1, 0, 0};

void IRAM_ATTR onTick() {
  // Pulses started on the previous tick end now: 25 us pulses. Active level
  // per Pins::STEP_ACTIVE_LOW (common anode: idle HIGH, pulse LOW).
  constexpr std::uint32_t kActiveReg = Pins::STEP_ACTIVE_LOW ? GPIO_OUT_W1TC_REG : GPIO_OUT_W1TS_REG;
  constexpr std::uint32_t kIdleReg = Pins::STEP_ACTIVE_LOW ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG;
  if (g_pendingClear) {
    REG_WRITE(kIdleReg, g_pendingClear);
    g_pendingClear = 0;
  }
  const std::uint32_t mask = g_core.tick();
  if (mask) {
    REG_WRITE(kActiveReg, mask);
    g_pendingClear = mask;
  }
}

hw_timer_t* g_timer = nullptr;
volatile bool g_timerReady = false;

void timerTask(void*) {
  // The interrupt is allocated on the core that installs it: core 0, away from
  // the UI, display and SD traffic of the loop task on core 1.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  g_timer = timerBegin(1000000);
  timerAttachInterrupt(g_timer, &onTick);
  timerAlarm(g_timer, 1000000 / kTickHz, true, 0);
#else
  g_timer = timerBegin(0, 80, true);
  timerAttachInterrupt(g_timer, &onTick, true);
  timerAlarmWrite(g_timer, 1000000 / kTickHz, true);
  timerAlarmEnable(g_timer);
#endif
  g_timerReady = true;
  vTaskDelete(nullptr);
}

void setDirPin(int axis, int sign) {
  bool high = sign > 0;
  if (g_dirInvert[axis]) high = !high;
  digitalWrite(Pins::DIR[axis], high ? HIGH : LOW);
}

std::int64_t readPos(int axis) {
  // 64-bit values written on the other core: read until two reads agree.
  std::int64_t a, b;
  do {
    a = g_core.pos[axis];
    b = g_core.pos[axis];
  } while (a != b);
  return a;
}

void waitIdle() {
  while (g_core.busy) delay(1);
}

void pulse(int axis, int periodUs) {
  digitalWrite(Pins::STEP[axis], !Pins::stepIdleLevel());
  delayMicroseconds(5);
  digitalWrite(Pins::STEP[axis], Pins::stepIdleLevel());
  if (periodUs > 5) delayMicroseconds(periodUs - 5);
}

}  // namespace

void begin() {
  for (int i = 0; i < kAxisCount; ++i) {
    pinMode(Pins::STEP[i], OUTPUT);
    digitalWrite(Pins::STEP[i], Pins::stepIdleLevel());
    pinMode(Pins::DIR[i], OUTPUT);
    digitalWrite(Pins::DIR[i], LOW);
    g_core.stepMask[i] = 1u << Pins::STEP[i];  // all step pins are below GPIO32
    g_core.pos[i] = 0;
  }
  pinMode(Pins::HOME_X, INPUT);  // GPIO35: input-only, external pull-up
  pinMode(Pins::HOME_Z, INPUT_PULLUP);
  if (!g_timer) {
    xTaskCreatePinnedToCore(timerTask, "steptimer", 4096, nullptr, 20, nullptr, 0);
    while (!g_timerReady) delay(1);
  }
}

void configure(const Hob::Settings& settings) {
  for (int i = 0; i < kAxisCount; ++i) g_dirInvert[i] = settings.dirInvert[i];
}

bool start(const std::int64_t target[kAxisCount], double masterHz,
           double accelStepsPerS2) {
  waitIdle();
  std::int64_t delta[kAxisCount];
  for (int i = 0; i < kAxisCount; ++i) delta[i] = target[i] - readPos(i);
  masterHz = std::min(std::max(masterHz, 1.0), kMaxMasterHz);
  const std::int64_t master = g_core.setup(delta, masterHz, kStartHz,
                                           std::max(accelStepsPerS2, 1.0), kTickHz);
  if (master == 0) return false;
  for (int i = 0; i < kAxisCount; ++i) setDirPin(i, g_core.dir[i]);
  delayMicroseconds(10);  // DM542: DIR must lead the first STEP by 5 us
  __sync_synchronize();
  g_core.busy = true;  // published last: the ISR starts on its next tick
  return true;
}

bool busy() { return g_core.busy; }

void requestStop() { g_core.stopReq = true; }
bool stopRequested() { return g_core.stopReq; }

float progress() {
  if (g_core.master <= 0) return 0.0f;
  return static_cast<float>(static_cast<double>(g_core.done) /
                            static_cast<double>(g_core.master));
}

std::int64_t position(int axis) { return readPos(axis); }

void setPosition(int axis, std::int64_t steps) {
  waitIdle();
  g_core.pos[axis] = steps;
}

bool homePressed(int axis) {
  const int pin = axis == Hob::AX_X ? Pins::HOME_X : Pins::HOME_Z;
  return digitalRead(pin) == LOW;
}

bool home(int axis, const Hob::Settings& s, AbortCheck abortCheck) {
  waitIdle();
  if (DebugSerial::fakeHome()) {
    delay(300);
    g_core.pos[axis] = axis == Hob::AX_X ? llround((double)s.xMax * s.xStepsPerMm) : 0;
    return true;
  }
  const float stepsPerMm = axis == Hob::AX_X ? s.xStepsPerMm : s.zStepsPerMm;
  const float travel = axis == Hob::AX_X ? s.xMax : s.zTravel;
  const long approachLimit = lroundf((travel + 5.0f) * stepsPerMm);
  const long releaseLimit = lroundf(10.0f * stepsPerMm);
  const int toSwitch = +1;  // both switches sit at the + end of their axis
  // mm/min -> pulse period in us for this axis.
  auto periodUs = [&](float mmPerMin) {
    const double hz = std::max(1.0, (double)mmPerMin * stepsPerMm / 60.0);
    return (int)std::max(20.0, std::min(100000.0, 1e6 / hz));
  };
  const int backoffUs = periodUs(s.homeBackoff);
  const int fastUs = periodUs(s.homeFast);
  const int slowUs = periodUs(s.homeSlow);
  long count = 0;

  auto aborted = [&]() {
    if ((++count & 0xFF) == 0) yield();
    return abortCheck && abortCheck();
  };

  // 1. Already pressed: back off until it releases.
  setDirPin(axis, -toSwitch);
  delayMicroseconds(10);
  for (long n = 0; homePressed(axis); ++n) {
    if (n > releaseLimit || aborted()) return false;
    pulse(axis, backoffUs);
  }
  // 2. Approach until pressed.
  setDirPin(axis, toSwitch);
  delayMicroseconds(10);
  for (long n = 0; !homePressed(axis); ++n) {
    if (n > approachLimit || aborted()) return false;
    pulse(axis, fastUs);
  }
  // 3. Slowly back off until it releases: that edge is the reference.
  setDirPin(axis, -toSwitch);
  delayMicroseconds(10);
  for (long n = 0; homePressed(axis); ++n) {
    if (n > releaseLimit || aborted()) return false;
    pulse(axis, slowUs);
  }
  g_core.pos[axis] = axis == Hob::AX_X ? llround((double)s.xMax * s.xStepsPerMm) : 0;
  return true;
}

}  // namespace Motion
