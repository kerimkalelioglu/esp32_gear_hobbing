#pragma once
// The step generator's per-tick logic, free of hardware so the host tests run
// the exact code the timer interrupt runs.
//
// Each tick advances a linear velocity ramp and a 32-bit phase accumulator;
// every accumulator overflow is one master step, which a Bresenham distributor
// hands to the axes. Ratios between axes therefore hold for the whole move,
// ramps included. Integer only: no FPU use inside the interrupt.

#include <cstdint>

#if defined(ARDUINO)
#include <esp_attr.h>
#define STEPCORE_INLINE inline __attribute__((always_inline))
#else
#define STEPCORE_INLINE inline
#endif

namespace StepCore {

constexpr int kAxes = 4;
constexpr double kQ48 = 281474976710656.0;  // 2^48

struct Core {
  // Configured per move (foreground, while idle)
  std::uint32_t stepMask[kAxes] = {};
  std::int64_t steps[kAxes] = {};
  std::int64_t cnt[kAxes] = {};
  std::int8_t dir[kAxes] = {1, 1, 1, 1};
  std::int64_t master = 0;
  std::uint64_t vmax = 0, vmin = 0, dv = 0;  // Q48 steps per tick
  // Running state
  volatile std::int64_t pos[kAxes] = {};
  volatile std::int64_t done = 0;
  std::int64_t accelSteps = 0;
  std::uint64_t vel = 0;
  std::uint32_t acc = 0;
  std::uint8_t phase = 0;  // 0 accelerate, 1 cruise, 2 decelerate
  volatile bool busy = false;
  volatile bool stopReq = false;

  static std::uint64_t rateToQ48(double hz, double tickHz) {
    return static_cast<std::uint64_t>(hz / tickHz * kQ48);
  }

  // Prepares a move of the given relative steps. Returns the master count.
  std::int64_t setup(const std::int64_t delta[kAxes], double masterHz, double startHz,
                     double accel, double tickHz) {
    std::int64_t m = 0;
    for (int i = 0; i < kAxes; ++i) {
      dir[i] = delta[i] >= 0 ? 1 : -1;
      steps[i] = delta[i] >= 0 ? delta[i] : -delta[i];
      if (steps[i] > m) m = steps[i];
    }
    for (int i = 0; i < kAxes; ++i) cnt[i] = m / 2;  // centred Bresenham error
    if (startHz > masterHz) startHz = masterHz;
    vmax = rateToQ48(masterHz, tickHz);
    vmin = rateToQ48(startHz, tickHz);
    dv = rateToQ48(accel / tickHz, tickHz);
    if (dv == 0) dv = 1;
    vel = vmin;
    phase = vmin >= vmax ? 1 : 0;
    acc = 0;
    master = m;
    done = 0;
    accelSteps = 0;
    stopReq = false;
    return m;
  }

  // One timer tick. Returns the mask of step pins to raise (0: none).
  STEPCORE_INLINE std::uint32_t tick() {
    if (!busy) return 0;
    if (phase == 0) {
      vel += dv;
      if (vel >= vmax) {
        vel = vmax;
        phase = 1;
      }
    } else if (phase == 2) {
      vel = (vel > vmin + dv) ? vel - dv : vmin;
    }

    const std::uint32_t before = acc;
    acc += static_cast<std::uint32_t>(vel >> 16);
    if (acc >= before) return 0;  // no overflow: no master step

    std::uint32_t mask = 0;
    for (int i = 0; i < kAxes; ++i) {
      cnt[i] += steps[i];
      if (cnt[i] >= master) {
        cnt[i] -= master;
        mask |= stepMask[i];
        pos[i] = pos[i] + dir[i];
      }
    }
    const std::int64_t d = done + 1;
    done = d;
    if (phase == 0) ++accelSteps;

    const std::int64_t left = master - d;
    if (left <= 0) {
      busy = false;
      return mask;
    }
    // Symmetric ramp: brake once the steps left equal the steps it took to
    // accelerate. A stop request brakes at once and ends at the start rate.
    if (phase != 2 && (left <= accelSteps || stopReq)) phase = 2;
    if (stopReq && phase == 2 && vel <= vmin) busy = false;
    return mask;
  }
};

}  // namespace StepCore
