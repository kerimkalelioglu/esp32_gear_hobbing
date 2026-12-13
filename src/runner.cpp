#include "runner.h"

#include <Arduino.h>

#include <algorithm>
#include <cstdio>

#include "buttons.h"
#include "gui.h"
#include "motion.h"
#include "storage.h"

namespace Runner {
namespace {

using namespace Hob;

bool g_homed[2] = {false, false};  // X, Z

struct Ctx {
  const Job* job = nullptr;
  const Plan* plan = nullptr;
  const char* phase = "";
  char step[48] = "";
  char rate[32] = "";
  std::uint32_t startedMs = 0;
  float doneUnits = 0;   // completed work units (for the progress bar)
  float totalUnits = 1;  // GEAR: 1 cut, WORM: number of passes
  bool inCut = false;    // the running move counts towards progress
  bool stopping = false;
  bool ignoreButtons = false;  // the retract after a STOP must finish
  std::uint32_t lastDraw = 0;
};

Ctx g;

bool anyButton() { return Buttons::anyRaw(); }

// Phase change: shown on screen and logged with the axis positions.
void setPhase(const char* phase) {
  g.phase = phase;
  const Settings& s = Storage::settings();
  Serial.printf("[RUN] %-12s %s  X%.3f Z%.3f B%.3f C%.3f\n", phase, g.step,
                Motion::position(AX_X) / (double)s.xStepsPerMm,
                Motion::position(AX_Z) / (double)s.zStepsPerMm,
                Motion::position(AX_B) / (double)s.bStepsPerRev,
                Motion::position(AX_C) / (double)s.cStepsPerRev);
}

void draw(bool force = false) {
  const std::uint32_t now = millis();
  if (!force && now - g.lastDraw < 250) return;
  g.lastDraw = now;
  const Settings& s = Storage::settings();
  Gui::RunView v;
  v.title = g.job ? g.job->name : "";
  v.phase = g.phase;
  v.step = g.step;
  float units = g.doneUnits + (g.inCut ? Motion::progress() : 0.0f);
  v.progress = units / g.totalUnits;
  v.x = Motion::position(AX_X) / (double)s.xStepsPerMm;
  v.z = Motion::position(AX_Z) / (double)s.zStepsPerMm;
  v.b = Motion::position(AX_B) / (double)s.bStepsPerRev;
  v.c = Motion::position(AX_C) / (double)s.cStepsPerRev;
  v.elapsedS = (now - g.startedMs) / 1000;
  if (g.plan) {
    const double total = g.plan->estMinutes * 60.0;
    v.remainingS = (std::int32_t)std::max(0.0, total - v.elapsedS);
  }
  v.rate = g.rate;
  v.stopping = g.stopping;
  Gui::run(v);
}

// Waits for the running move; any button turns into a controlled stop.
bool waitMove() {
  while (Motion::busy()) {
    if (!g.stopping && !g.ignoreButtons && anyButton()) {
      g.stopping = true;
      Motion::requestStop();
      draw(true);
    }
    draw();
    delay(2);
  }
  return !g.stopping;
}

void currentTarget(std::int64_t t[kAxisCount]) {
  for (int i = 0; i < kAxisCount; ++i) t[i] = Motion::position(i);
}

bool moveRapid(const std::int64_t target[kAxisCount]) {
  std::int64_t delta[kAxisCount];
  for (int i = 0; i < kAxisCount; ++i) delta[i] = target[i] - Motion::position(i);
  const Settings& s = Storage::settings();
  if (!Motion::start(target, rapidMasterRate(delta, s), s.accel)) return !g.stopping;
  return waitMove();
}

bool rapidAxis(int axis, std::int64_t steps) {
  std::int64_t t[kAxisCount];
  currentTarget(t);
  t[axis] = steps;
  return moveRapid(t);
}

bool moveSync(const std::int64_t target[kAxisCount], double masterHz) {
  if (!Motion::start(target, masterHz, Storage::settings().accel)) return !g.stopping;
  g.inCut = true;
  const bool ok = waitMove();
  g.inCut = false;
  return ok;
}

std::int64_t xHomeSteps() {
  const Settings& s = Storage::settings();
  return mmToSteps(s.xMax, s.xStepsPerMm);
}

// After a STOP: pull the tool radially out of the work. Not interruptible.
void retractAfterStop() {
  setPhase("RETRACTING X");
  g.stopping = false;
  g.ignoreButtons = true;
  rapidAxis(AX_X, xHomeSteps());
  g.ignoreButtons = false;
  g.stopping = true;
}

bool homeWithScreen(int axis, const char* phase) {
  setPhase(phase);
  draw(true);
  Buttons::waitRelease();
  const bool ok = Motion::home(axis, Storage::settings(), anyButton);
  g_homed[axis == AX_X ? 0 : 1] = ok;
  return ok;
}

Result runGear(const Plan& p) {
  g.totalUnits = 1;
  std::snprintf(g.rate, sizeof(g.rate), "B %.0f RPM   FEED %.2f MM/REV", p.rpm,
                (double)g.job->zFeed);
  if (!homeWithScreen(AX_X, "HOMING X") || !homeWithScreen(AX_Z, "HOMING Z"))
    return Result::HomeFailed;

  setPhase("Z TO START");
  if (!rapidAxis(AX_Z, p.zStartSteps)) return Result::Stopped;
  setPhase("X TO DEPTH");
  if (!rapidAxis(AX_X, p.xCutSteps)) return Result::Stopped;

  setPhase("HOBBING");
  std::snprintf(g.step, sizeof(g.step), "X %.3f  Z %.2f > %.2f", p.xTarget, p.zStart, p.zEnd);
  std::int64_t t[kAxisCount];
  currentTarget(t);
  t[AX_Z] = p.zEndSteps;
  t[AX_B] += p.bMoveSteps;
  t[AX_C] += p.cMoveSteps;
  if (!moveSync(t, p.cutMasterHz)) {
    retractAfterStop();
    return Result::Stopped;
  }
  g.doneUnits = 1;

  setPhase("RETRACT");
  if (!rapidAxis(AX_X, xHomeSteps())) return Result::Stopped;
  if (!rapidAxis(AX_Z, 0)) return Result::Stopped;
  return Result::Done;
}

// Next C position at or after `now`, turning only in `sign` direction, that is
// congruent to `phase` modulo one work revolution.
std::int64_t nextPhase(std::int64_t now, std::int64_t phase, int sign, std::int64_t rev) {
  std::int64_t fwd = (sign * (phase - now)) % rev;
  if (fwd < 0) fwd += rev;
  return now + sign * fwd;
}

Result runWorm(const Plan& p) {
  const Settings& s = Storage::settings();
  const int passesPerStart = p.passes + 1;  // + spring pass
  g.totalUnits = (float)(p.starts * passesPerStart);
  std::snprintf(g.rate, sizeof(g.rate), "C %.0f RPM   LEAD %.3f MM", p.rpm, p.lead);
  if (!homeWithScreen(AX_X, "HOMING X") || !homeWithScreen(AX_Z, "HOMING Z"))
    return Result::HomeFailed;

  setPhase("X TO SAFE");
  if (!rapidAxis(AX_X, p.xSafeSteps)) return Result::Stopped;

  const std::int64_t c0 = Motion::position(AX_C);
  for (int start = 0; start < p.starts; ++start) {
    const std::int64_t phase = c0 + p.cSign * start * p.cIndexSteps;
    for (int pass = 1; pass <= passesPerStart; ++pass) {
      const bool spring = pass > p.passes;
      std::snprintf(g.step, sizeof(g.step), "%s %d/%d   START %d/%d",
                    spring ? "SPRING" : "PASS", spring ? (int)p.passes : pass,
                    (int)p.passes, start + 1, (int)p.starts);

      // Z back to the pre-approach point while C turns on to the cut phase.
      setPhase("RETURN");
      std::int64_t t[kAxisCount];
      currentTarget(t);
      t[AX_Z] = p.zPreSteps;
      t[AX_C] = nextPhase(t[AX_C], phase, p.cSign, p.cRevSteps);
      if (!moveRapid(t)) return retractAfterStop(), Result::Stopped;
      // Last Z motion before the cut is always in the cut direction (backlash).
      if (!rapidAxis(AX_Z, p.zStartSteps)) return retractAfterStop(), Result::Stopped;

      setPhase("X INFEED");
      const double x = wormPassX(p, pass);
      if (!rapidAxis(AX_X, mmToSteps(x, s.xStepsPerMm))) return retractAfterStop(), Result::Stopped;

      setPhase("THREADING");
      currentTarget(t);
      t[AX_Z] = p.zEndSteps;
      t[AX_C] += p.cSign * p.cPassSteps;
      if (!moveSync(t, p.wormCutMasterHz)) return retractAfterStop(), Result::Stopped;
      g.doneUnits += 1;

      setPhase("X RETRACT");
      if (!rapidAxis(AX_X, p.xSafeSteps)) return retractAfterStop(), Result::Stopped;
    }
  }

  setPhase("PARK");
  if (!rapidAxis(AX_X, xHomeSteps())) return Result::Stopped;
  if (!rapidAxis(AX_Z, 0)) return Result::Stopped;
  return Result::Done;
}

}  // namespace

Result run(const Tool& tool, const Job& job, const Plan& plan) {
  (void)tool;
  g = Ctx{};
  g.job = &job;
  g.plan = &plan;
  g.startedMs = millis();
  Motion::configure(Storage::settings());
  Buttons::waitRelease();
  const Result r = job.type == JobType::Gear ? runGear(plan) : runWorm(plan);
  if (r == Result::HomeFailed) invalidateHome();
  Buttons::waitRelease();
  return r;
}

bool homeAxis(int axis) {
  g = Ctx{};
  g.startedMs = millis();
  Motion::configure(Storage::settings());
  return homeWithScreen(axis, axis == AX_X ? "HOMING X" : "HOMING Z");
}

bool homeAll() { return homeAxis(AX_X) && homeAxis(AX_Z); }

bool homed() { return g_homed[0] && g_homed[1]; }
void invalidateHome() { g_homed[0] = g_homed[1] = false; }

}  // namespace Runner
