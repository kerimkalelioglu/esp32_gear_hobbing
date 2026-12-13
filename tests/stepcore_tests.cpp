// Host simulation of the step generator (src/stepcore.h): the same tick code
// the timer interrupt runs, clocked tick by tick.
//   g++ -std=c++17 -Wall -Wextra -Werror -Isrc tests/stepcore_tests.cpp -o stepcore_tests

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "stepcore.h"

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      ++g_failures;                                               \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                             \
  } while (0)

constexpr double kTick = 40000.0;

struct Result {
  long long ticks = 0;
  long long minGap[4] = {1LL << 60, 1LL << 60, 1LL << 60, 1LL << 60};
  double maxRatioError = 0;  // steps, worst deviation from the exact ratio
  double peakHz = 0;
  double endHz = 0;  // step rate over the last master steps
};

// Runs a move to completion (or until `stopAtTick`, where a stop is requested).
Result simulate(StepCore::Core& c, const long long delta[4], double hz, double accel,
                long long stopAtTick = -1) {
  Result r;
  std::int64_t d[4];
  for (int i = 0; i < 4; ++i) {
    d[i] = delta[i];
    c.stepMask[i] = 1u << i;
    c.pos[i] = 0;
  }
  c.setup(d, hz, 400.0, accel, kTick);
  c.busy = true;
  long long lastStep[4] = {-10, -10, -10, -10};
  while (c.busy) {
    if (r.ticks == stopAtTick) c.stopReq = true;
    const std::uint32_t mask = c.tick();
    for (int i = 0; i < 4; ++i) {
      if (mask & (1u << i)) {
        if (lastStep[i] >= 0) r.minGap[i] = std::min(r.minGap[i], r.ticks - lastStep[i]);
        lastStep[i] = r.ticks;
      }
    }
    // Ratio check against the exact proportional position.
    if (c.master > 0) {
      for (int i = 0; i < 4; ++i) {
        const double exact = (double)c.done * (double)c.steps[i] / (double)c.master;
        const double err = std::fabs(std::fabs((double)c.pos[i]) - exact);
        r.maxRatioError = std::max(r.maxRatioError, err);
      }
    }
    const double v = (double)(c.vel >> 16) / 4294967296.0 * kTick;
    r.peakHz = std::max(r.peakHz, v);
    ++r.ticks;
    if (r.ticks > 400000000LL) break;
  }
  r.endHz = (double)(c.vel >> 16) / 4294967296.0 * kTick;
  return r;
}

static void testGearLikeMoveKeepsRatio() {
  StepCore::Core c;
  // B 30 work revolutions of a 30-tooth gear, C follows, Z feeds.
  const long long delta[4] = {0, -46000, 48000, 4800};
  const Result r = simulate(c, delta, 13333.0, 40000.0);
  CHECK(!c.busy);
  CHECK(c.pos[0] == 0 && c.pos[1] == -46000 && c.pos[2] == 48000 && c.pos[3] == 4800);
  CHECK(r.maxRatioError <= 1.0);
  for (int i = 1; i < 4; ++i) CHECK(r.minGap[i] >= 2);  // pulse low for >= 1 tick
  CHECK(std::fabs(r.peakHz - 13333.0) < 5.0);
  // Time: cruise plus one ramp (accelerating and braking share the same area).
  const double expected = 48000.0 / 13333.0 + 13333.0 / 40000.0;
  CHECK(std::fabs(r.ticks / kTick - expected) < 0.1);
  CHECK(r.endHz < 700.0);  // it really braked down
}

static void testExactRatioOverLongMove() {
  StepCore::Core c;
  // 3 C steps per 10 B steps, many thousand times: no accumulated drift.
  const long long delta[4] = {0, 0, 1000000, 300000};
  const Result r = simulate(c, delta, 20000.0, 40000.0);
  CHECK(c.pos[2] == 1000000 && c.pos[3] == 300000);
  CHECK(r.maxRatioError <= 1.0);
  CHECK(r.minGap[2] >= 2);
}

static void testShortMoveTriangleProfile() {
  StepCore::Core c;
  const long long delta[4] = {300, 0, 0, 0};  // too short to reach 6000 Hz
  const Result r = simulate(c, delta, 6000.0, 40000.0);
  CHECK(c.pos[0] == 300);
  CHECK(r.peakHz < 6000.0);
  CHECK(r.endHz < 1000.0);
}

static void testSlowMoveNoRamp() {
  StepCore::Core c;
  const long long delta[4] = {0, 0, 0, -50};
  const Result r = simulate(c, delta, 200.0, 40000.0);  // below the start rate
  CHECK(c.pos[3] == -50);
  CHECK(std::fabs(r.ticks / kTick - 50.0 / 200.0) < 0.01);
}

static void testStopRequestBrakes() {
  StepCore::Core c;
  const long long delta[4] = {0, 20000, 0, 80000};
  const Result r = simulate(c, delta, 20000.0, 40000.0, 40000);  // stop after 1 s
  CHECK(!c.busy);
  CHECK(c.done < c.master);
  CHECK(c.pos[3] > 0 && c.pos[3] < 80000);
  CHECK(r.maxRatioError <= 1.0);  // Z and C still in step when stopped early
  CHECK(r.endHz <= 401.0);
  // Braking from 20 kHz at 40000 steps/s^2 takes about 0.5 s.
  CHECK(r.ticks / kTick > 1.4 && r.ticks / kTick < 1.6);
}

static void testZeroMove() {
  StepCore::Core c;
  std::int64_t d[4] = {0, 0, 0, 0};
  CHECK(c.setup(d, 1000, 400, 40000, kTick) == 0);
}

int main() {
  testGearLikeMoveKeepsRatio();
  testExactRatioOverLongMove();
  testShortMoveTriangleProfile();
  testSlowMoveNoRamp();
  testStopRequestBrakes();
  testZeroMove();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
