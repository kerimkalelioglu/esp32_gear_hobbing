// Host-side tests for src/calc.cpp.
//   g++ -std=c++17 -Wall -Wextra -Werror -Isrc tests/calc_tests.cpp src/calc.cpp -o calc_tests

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "calc.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

using namespace Hob;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                    \
  do {                                                                 \
    ++g_checks;                                                        \
    if (!(cond)) {                                                     \
      ++g_failures;                                                    \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);      \
    }                                                                  \
  } while (0)

#define NEAR(a, b, tol)                                                          \
  do {                                                                           \
    ++g_checks;                                                                  \
    const double va = (a), vb = (b);                                             \
    if (std::fabs(va - vb) > (tol)) {                                            \
      ++g_failures;                                                              \
      std::printf("FAIL %s:%d  %s = %.6f, expected %.6f\n", __FILE__, __LINE__, \
                  #a, va, vb);                                                   \
    }                                                                            \
  } while (0)

static bool hasNote(const Plan& p, const char* fragment) {
  for (int i = 0; i < p.noteCount; ++i)
    if (std::strstr(p.notes[i].text, fragment)) return true;
  return false;
}

static Tool hob() {
  Tool t;
  t.used = 1;
  t.type = ToolType::Hob;
  t.module = 0.5f;
  t.outerDia = 30.2f;
  t.leadAngle = 4.0f;
  t.starts = 1;
  t.hand = Hand::RH;
  t.bRpm = 200;
  t.bDir = Rot::CW;
  return t;
}

static Job spur() {
  Job j;
  j.used = 1;
  j.type = JobType::Gear;
  j.module = 0.5f;
  j.teeth = 30;
  j.helix = 0;
  j.faceWidth = 12;
  j.zFeed = 0.1f;
  j.zRef = -15;
  return j;
}

static void testSpurGeometryMatchesOldCalculator() {
  Settings s;
  const Plan p = makePlan(hob(), spur(), s);
  CHECK(p.startAllowed());
  CHECK(p.warnings == 0);
  // Old calculator: P2 = dia/2 + m*(z/cos(b) - 2.5)/2 = 15.1 + 6.875
  NEAR(p.xTarget, 21.975, 1e-4);
  NEAR(p.minStockDia, 16.0, 1e-6);  // m*(z+2)
  NEAR(p.minStockLen, 12.0, 1e-6);
  NEAR(p.depth, 1.125, 1e-9);
  NEAR(p.headAngle, 4.0, 1e-9);  // spur: head = hob lead angle
  CHECK(p.xCutSteps == std::llround(21.975 * 1600.0));
}

static void testSpurApproachAndZ() {
  Settings s;
  const Plan p = makePlan(hob(), spur(), s);
  const double h = 1.125, D = 30.2;
  const double lz = std::sqrt(h * (D - h)) / std::cos(4.0 * M_PI / 180.0) + 1.0;
  NEAR(p.zStart, -15.0 + lz, 1e-6);
  NEAR(p.zEnd, -15.0 - 12.0 - lz, 1e-6);
  CHECK(p.zStart < 0 && p.zEnd > -55);
}

static void testSpurIndexingIsExact() {
  Settings s;
  const Plan p = makePlan(hob(), spur(), s);
  // C must turn exactly k/z of B (scaled by steps per rev): 4800/1600 * 1/30.
  CHECK(p.bMoveSteps > 0);
  CHECK(p.bMoveSteps % 30 == 0);
  CHECK(p.cMoveSteps * 30 * 1600 == p.bMoveSteps * 1 * 4800);
  // B turns z/k times per work revolution; work turns zTravel/feed times.
  const double workRevs = (p.zStart - p.zEnd) / 0.1;
  NEAR((double)p.bMoveSteps / 1600.0, workRevs * 30.0, 30.0);
}

static void testDirectionsAndCalibrationFlips() {
  Settings s;
  Tool t = hob();
  t.bDir = Rot::CCW;
  Plan p = makePlan(t, spur(), s);
  CHECK(p.bMoveSteps < 0 && p.cMoveSteps < 0);  // old machine: C follows B sign
  t.hand = Hand::LH;
  p = makePlan(t, spur(), s);
  CHECK(p.bMoveSteps < 0 && p.cMoveSteps > 0);
  s.invSync = 1;
  p = makePlan(t, spur(), s);
  CHECK(p.cMoveSteps < 0);
}

static void testHelicalDifferential() {
  Settings s;
  Job j = spur();
  j.helix = 15;
  j.hand = Hand::LH;
  Tool t = hob();  // RH hob on LH gear -> head = beta + gamma
  Plan p = makePlan(t, j, s);
  CHECK(p.startAllowed());
  NEAR(p.headAngle, 19.0, 1e-9);
  const double mt = 0.5 / std::cos(15 * M_PI / 180);
  NEAR(p.minStockDia, mt * 30 + 1.0, 1e-6);
  // Expected C for a plan: indexing part + signed differential over its Z travel.
  auto expectedC = [](const Plan& plan, int diffSign) {
    const double zTravel = plan.zStart - plan.zEnd;
    const double diff = zTravel * std::sin(15 * M_PI / 180) / (M_PI * 0.5 * 30) * 4800;
    const double base = (double)plan.bMoveSteps * 4800.0 / (30.0 * 1600.0);
    return base + diffSign * diff;
  };
  NEAR((double)p.cMoveSteps, expectedC(p, +1), 1.0);  // old calculator: LH adds
  j.hand = Hand::RH;
  p = makePlan(t, j, s);
  NEAR(p.headAngle, 11.0, 1e-9);  // same hand -> beta - gamma
  NEAR((double)p.cMoveSteps, expectedC(p, -1), 1.0);
  s.invHelix = 1;
  p = makePlan(t, j, s);
  NEAR((double)p.cMoveSteps, expectedC(p, +1), 1.0);
}

static void testModuleMismatchWarns() {
  Settings s;
  Tool t = hob();
  t.module = 0.7f;
  const Plan p = makePlan(t, spur(), s);
  CHECK(p.startAllowed());
  CHECK(p.warnings == 1);
  CHECK(hasNote(p, "HOB M0.70 IS NOT JOB M0.50"));
}

static void testTypeMismatchBlocks() {
  Settings s;
  Tool thread;
  thread.type = ToolType::Thread;
  Plan p = makePlan(thread, spur(), s);
  CHECK(!p.startAllowed());
  Job worm;
  worm.type = JobType::Worm;
  p = makePlan(hob(), worm, s);
  CHECK(!p.startAllowed());
}

static void testStrokeLimitsBlock() {
  Settings s;
  Job j = spur();
  j.zRef = -2;  // approach would start beyond the home switch
  Plan p = makePlan(hob(), j, s);
  CHECK(!p.startAllowed());
  CHECK(hasNote(p, "PAST HOME"));
  j = spur();
  j.faceWidth = 40;
  j.zRef = -10;
  p = makePlan(hob(), j, s);
  CHECK(!p.startAllowed());
  CHECK(hasNote(p, "PAST LIMIT"));
  j = spur();
  j.teeth = 150;  // X = 15.1 + 36.875 = 51.98, beyond the 46.69 travel
  p = makePlan(hob(), j, s);
  CHECK(!p.startAllowed());
}

static void testSpeedLimitWarns() {
  Settings s;
  Tool t = hob();
  t.bRpm = 500;
  Job j = spur();
  j.teeth = 8;  // C turns relatively fast -> still fine
  Plan p = makePlan(t, j, s);
  NEAR(p.rpm, 500, 0.5);
  s.bMaxRpm = 300;  // 8000 Hz; 500 rpm needs 13333 Hz
  p = makePlan(t, j, s);
  CHECK(p.warnings == 1);
  NEAR(p.rpm, 300, 0.5);
}

static Tool threadTool() {
  Tool t;
  t.used = 1;
  t.type = ToolType::Thread;
  t.xOffset = 12.0f;
  t.cDir = Rot::CW;
  return t;
}

static Job worm() {
  Job j;
  j.used = 1;
  j.type = JobType::Worm;
  j.module = 1.0f;
  j.starts = 1;
  j.pitchDia = 12.0f;
  j.length = 20.0f;
  j.passes = 9;
  j.cRpm = 30;
  j.hand = Hand::RH;
  j.zRef = -10.0f;
  return j;
}

static void testWormGeometry() {
  Settings s;
  const Plan p = makePlan(threadTool(), worm(), s);
  CHECK(p.startAllowed());
  NEAR(p.lead, M_PI, 1e-9);
  NEAR(p.leadAngle, std::atan(1.0 / 12.0) * 180 / M_PI, 1e-9);
  NEAR(p.minStockDia, 14.0, 1e-9);
  NEAR(p.depth, 2.25, 1e-9);
  NEAR(p.passDepthMm, 0.25, 1e-9);
  NEAR(p.xTopMm, 12.0 + 7.0, 1e-6);
  NEAR(wormPassX(p, 1), 18.75, 1e-6);
  NEAR(wormPassX(p, 9), 12.0 + (12.0 - 2.5) / 2.0, 1e-6);  // root radius
  NEAR(wormPassX(p, 10), wormPassX(p, 9), 1e-9);           // spring pass
  NEAR(p.xSafe, 20.0, 1e-6);
}

static void testWormZAndPhase() {
  Settings s;
  Plan p = makePlan(threadTool(), worm(), s);
  CHECK(p.zCutDir == -1);  // RH + CW cuts toward Z-, as the operator prefers
  NEAR(p.zStart, -8.0, 1e-6);
  NEAR(p.zEnd, -32.0, 1e-6);
  CHECK(p.zPreSteps > p.zStartSteps);  // pre-approach from the home side
  CHECK(p.cIndexSteps == 4800);
  NEAR((double)p.cPassSteps, 24.0 / M_PI * 4800.0, 1.0);
  NEAR(p.rpm, 30, 1e-6);

  Job j = worm();
  j.hand = Hand::LH;
  p = makePlan(threadTool(), j, s);
  CHECK(p.zCutDir == 1);
  NEAR(p.zStart, -32.0, 1e-6);
  NEAR(p.zEnd, -8.0, 1e-6);
  CHECK(p.zPreSteps < p.zStartSteps);
  CHECK(hasNote(p, "TOWARD Z+"));

  j = worm();
  j.starts = 7;  // 4800 is not divisible by 7
  p = makePlan(threadTool(), j, s);
  CHECK(!p.startAllowed());
  j.starts = 3;
  p = makePlan(threadTool(), j, s);
  CHECK(p.cIndexSteps == 1600);
}

static void testWormRpmLimits() {
  Settings s;
  Job j = worm();
  j.cRpm = 60;  // m1 lead 3.14 mm -> 3.14 mm/s, Z max 6000/1828.6 = 3.28 mm/s
  Plan p = makePlan(threadTool(), j, s);
  NEAR(p.rpm, 60, 1e-6);
  CHECK(p.warnings == 0);
  j.starts = 2;  // lead doubles -> Z would need 6.28 mm/s
  p = makePlan(threadTool(), j, s);
  CHECK(p.warnings == 1);
  const double zMax = 6000.0 / 1828.6;
  NEAR(p.rpm, zMax * 60.0 / (2 * M_PI), 0.05);
  j = worm();
  j.cRpm = 90;  // above the machine cap of 60
  p = makePlan(threadTool(), j, s);
  NEAR(p.rpm, 60, 1e-6);
}

static void testLimitMasterRate() {
  Settings s;
  s.cMaxRpm = 150;  // 12000 Hz
  const std::int64_t steps[kAxisCount] = {0, 1000, 0, 4000};
  // master = C (4000); Z would run at 1/4 of the master rate.
  NEAR(limitMasterRate(steps, 50000, s), 12000, 1e-6);  // C rapid cap
  s.cMaxRpm = 375;  // 30000 Hz
  NEAR(limitMasterRate(steps, 50000, s), 20000, 1e-6);  // global cap
  s.zMaxFeed = (float)(4000 * 60 / 1828.6);  // 4000 Hz
  NEAR(limitMasterRate(steps, 50000, s), 16000, 0.05);  // Z cap: 4000 * 4
}

int main() {
  testSpurGeometryMatchesOldCalculator();
  testSpurApproachAndZ();
  testSpurIndexingIsExact();
  testDirectionsAndCalibrationFlips();
  testHelicalDifferential();
  testModuleMismatchWarns();
  testTypeMismatchBlocks();
  testStrokeLimitsBlock();
  testSpeedLimitWarns();
  testWormGeometry();
  testWormZAndPhase();
  testWormRpmLimits();
  testLimitMasterRate();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
