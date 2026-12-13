#include "calc.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace Hob {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;
constexpr double kXApproachClear = 1.0;  // extra Z beyond the hob's contact arc
constexpr double kZPreApproach = 1.0;    // worm: backlash take-up distance
constexpr std::int64_t kMaxSteps = (std::int64_t)1 << 40;

std::int64_t absll(std::int64_t v) { return v < 0 ? -v : v; }

double axisLimitHz(int axis, const Settings& s) { return s.axisMaxHz(axis); }


const char* handName(Hand h) { return h == Hand::RH ? "RH" : "LH"; }

// Common Z envelope check: everything must stay within 0 .. -zTravel.
void checkZ(Plan& p, const Settings& s, double lo, double hi) {
  if (hi > 0.0005) p.add(Sev::Error, "Z START PAST HOME BY %.2f MM", hi);
  if (lo < -s.zTravel - 0.0005)
    p.add(Sev::Error, "Z END PAST LIMIT BY %.2f MM", -s.zTravel - lo);
}

void planGear(Plan& p, const Tool& t, const Job& j, const Settings& s) {
  if (t.type != ToolType::Hob) {
    p.add(Sev::Error, "GEAR JOB NEEDS A HOB TOOL");
    return;
  }
  const double m = j.module, z = j.teeth, b = j.faceWidth, f = j.zFeed;
  const double D = t.outerDia, k = t.starts, beta = j.helix;
  if (m <= 0 || z < 1 || b <= 0 || f <= 0 || D <= 0 || k < 1 || t.bRpm <= 0) {
    p.add(Sev::Error, "INVALID TOOL OR JOB VALUE");
    return;
  }
  if (std::fabs(t.module - j.module) > 0.001)
    p.add(Sev::Warn, "HOB M%.2f IS NOT JOB M%.2f", t.module, j.module);

  const double cosb = std::cos(beta * kDeg);
  const double d = m / cosb * z;  // pitch diameter
  const double da = d + 2.0 * m;
  const double df = d - 2.5 * m;
  const double h = 2.25 * m;
  p.minStockDia = da;
  p.minStockLen = b;
  p.depth = h;
  if (D <= h) {
    p.add(Sev::Error, "HOB SMALLER THAN TOOTH DEPTH");
    return;
  }

  // Head angle: same hand subtracts the hob lead angle, opposite hand adds it.
  const double gamma = t.leadAngle;
  if (beta == 0.0) p.headAngle = gamma;
  else if (t.hand == j.hand) p.headAngle = beta - gamma;
  else p.headAngle = beta + gamma;

  p.xTarget = t.xOffset + D / 2.0 + df / 2.0;
  p.xCutSteps = mmToSteps(p.xTarget, s.xStepsPerMm);
  if (p.xTarget > s.xMax) p.add(Sev::Error, "X %.2f ABOVE MAX %.2f", p.xTarget, s.xMax);
  if (p.xTarget < 0) p.add(Sev::Error, "X %.2f BELOW ZERO", p.xTarget);

  // Approach/overrun so the hob is at full depth over the whole face width.
  const double cosEta = std::max(0.2, std::cos(p.headAngle * kDeg));
  const double lz = std::sqrt(h * (D - h)) / cosEta + kXApproachClear;
  p.zStart = j.zRef + lz;
  p.zEnd = j.zRef - b - lz;
  checkZ(p, s, p.zEnd, p.zStart);
  p.zStartSteps = mmToSteps(p.zStart, s.zStepsPerMm);
  p.zEndSteps = mmToSteps(p.zEnd, s.zStepsPerMm);
  const double zTravel = p.zStart - p.zEnd;

  // Indexing: B steps are kept a multiple of the tooth count so the C indexing
  // part comes out as a whole number of steps (no drift between teeth).
  const double workRevs = zTravel / f;
  const double units = std::llround(workRevs * s.bStepsPerRev / k);
  const std::int64_t bSteps = (std::int64_t)units * (std::int64_t)j.teeth;
  const std::int64_t cBase =
      std::llround((double)bSteps * k * s.cStepsPerRev / (z * s.bStepsPerRev));
  const double diffRevs = zTravel * std::sin(beta * kDeg) / (kPi * m * z);
  const std::int64_t cDiff = std::llround(diffRevs * s.cStepsPerRev);

  const int bSign = t.bDir == Rot::CW ? 1 : -1;
  const int syncSign = (t.hand == Hand::RH ? 1 : -1) * (s.invSync ? -1 : 1);
  const int diffSign = (j.hand == Hand::RH ? -1 : 1) * (s.invHelix ? -1 : 1);
  p.bMoveSteps = bSign * bSteps;
  p.cMoveSteps = bSign * syncSign * cBase + (beta == 0.0 ? 0 : diffSign * cDiff);
  if (absll(p.bMoveSteps) > kMaxSteps || absll(p.cMoveSteps) > kMaxSteps) {
    p.add(Sev::Error, "CUT TOO LONG, RAISE Z FEED");
    return;
  }

  // Speed: B runs at the tool rpm unless an axis limit forces it lower.
  p.rpmRequested = t.bRpm;
  const std::int64_t steps[kAxisCount] = {0, p.zEndSteps - p.zStartSteps,
                                          p.bMoveSteps, p.cMoveSteps};
  std::int64_t master = 0;
  for (std::int64_t v : steps) master = std::max(master, absll(v));
  const double bHz = t.bRpm * s.bStepsPerRev / 60.0;
  const double desired = bSteps > 0 ? bHz * (double)master / (double)bSteps : 0.0;
  p.cutMasterHz = limitMasterRate(steps, desired, s);
  p.rpm = desired > 0 ? t.bRpm * p.cutMasterHz / desired : 0.0;
  if (p.rpm < p.rpmRequested - 0.5)
    p.add(Sev::Warn, "B LIMITED TO %.0f RPM", p.rpm);
  p.estMinutes = p.rpm > 0 ? (double)bSteps / s.bStepsPerRev / p.rpm : 0.0;
}

void planWorm(Plan& p, const Tool& t, const Job& j, const Settings& s) {
  if (t.type != ToolType::Thread) {
    p.add(Sev::Error, "WORM JOB NEEDS A THREAD TOOL");
    return;
  }
  const double m = j.module, k = j.starts, d1 = j.pitchDia, L = j.length;
  if (m <= 0 || k < 1 || d1 <= 0 || L <= 0 || j.passes < 1 || j.cRpm < 1) {
    p.add(Sev::Error, "INVALID JOB VALUE");
    return;
  }
  p.cRevSteps = std::llround(s.cStepsPerRev);
  if (p.cRevSteps % j.starts != 0) {
    p.add(Sev::Error, "C STEPS NOT DIVISIBLE BY STARTS");
    return;
  }
  const double da1 = d1 + 2.0 * m;
  const double df1 = d1 - 2.5 * m;
  const double h = 2.25 * m;
  p.lead = kPi * m * k;
  p.leadAngle = std::atan(k * m / d1) / kDeg;
  p.minStockDia = da1;
  p.minStockLen = L;
  p.depth = h;
  if (df1 <= 0) {
    p.add(Sev::Error, "PITCH DIA TOO SMALL FOR MODULE");
    return;
  }

  p.passes = j.passes;
  p.starts = j.starts;
  p.passDepthMm = h / j.passes;
  p.xTopMm = t.xOffset + da1 / 2.0;
  p.xTarget = t.xOffset + df1 / 2.0;
  p.xSafe = p.xTopMm + s.xSafeClear;
  p.xSafeSteps = mmToSteps(p.xSafe, s.xStepsPerMm);
  if (p.xSafe > s.xMax) p.add(Sev::Error, "X SAFE %.2f ABOVE MAX %.2f", p.xSafe, s.xMax);
  if (p.xTarget < 0) p.add(Sev::Error, "X %.2f BELOW ZERO", p.xTarget);

  // The work turns the way the tool's rake face needs; the hand then decides
  // which way Z must travel (like a lathe: LH means feeding the other way).
  p.cSign = t.cDir == Rot::CW ? 1 : -1;
  const int handSign = j.hand == Hand::RH ? 1 : -1;
  p.zCutDir = (std::int8_t)(-handSign * p.cSign * (s.invThread ? -1 : 1));
  const double r = s.threadRunout;
  if (p.zCutDir < 0) {
    p.zStart = j.zRef + r;
    p.zEnd = j.zRef - L - r;
  } else {
    p.zStart = j.zRef - L - r;
    p.zEnd = j.zRef + r;
  }
  const double zPre = p.zStart - p.zCutDir * kZPreApproach;
  checkZ(p, s, std::min(std::min(p.zStart, p.zEnd), zPre),
         std::max(std::max(p.zStart, p.zEnd), zPre));
  p.zStartSteps = mmToSteps(p.zStart, s.zStepsPerMm);
  p.zEndSteps = mmToSteps(p.zEnd, s.zStepsPerMm);
  p.zPreSteps = mmToSteps(zPre, s.zStepsPerMm);
  if (p.zCutDir > 0) p.add(Sev::Info, "%s THREAD CUTS TOWARD Z+", handName(j.hand));

  const double zTravel = std::fabs(p.zEnd - p.zStart);
  p.cPassSteps = std::llround(zTravel / p.lead * s.cStepsPerRev);
  p.cIndexSteps = p.cRevSteps / j.starts;

  // C rpm: requested, capped by the machine setting and by every axis limit.
  p.rpmRequested = j.cRpm;
  double rpm = std::min<double>(j.cRpm, s.threadMaxRpm);
  const std::int64_t steps[kAxisCount] = {0, p.zEndSteps - p.zStartSteps, 0,
                                          p.cSign * p.cPassSteps};
  std::int64_t master = 0;
  for (std::int64_t v : steps) master = std::max(master, absll(v));
  const double cHz = rpm * s.cStepsPerRev / 60.0;
  const double desired =
      p.cPassSteps > 0 ? cHz * (double)master / (double)p.cPassSteps : 0.0;
  p.wormCutMasterHz = limitMasterRate(steps, desired, s);
  p.rpm = desired > 0 ? rpm * p.wormCutMasterHz / desired : 0.0;
  if (p.rpm < p.rpmRequested - 0.5)
    p.add(Sev::Warn, "C LIMITED TO %.0f RPM", p.rpm);

  // Return stroke: Z back while C keeps turning forward up to the next phase.
  const std::int64_t back[kAxisCount] = {0, p.zStartSteps - p.zEndSteps, 0,
                                         p.cRevSteps};
  p.wormReturnMasterHz = rapidMasterRate(back, s);

  const double cutSec = p.rpm > 0 ? zTravel / (p.lead * p.rpm / 60.0) : 0.0;
  const double retSec = zTravel * s.zStepsPerMm / std::max<double>(1, s.axisMaxHz(AX_Z));
  const int totalPasses = j.starts * (j.passes + 1);
  p.estMinutes = totalPasses * (cutSec + retSec + 1.0) / 60.0;
}

}  // namespace

void Plan::add(Sev sev, const char* format, ...) {
  if (sev == Sev::Error) ++errors;
  if (sev == Sev::Warn) ++warnings;
  if (noteCount >= kMaxNotes) return;
  Note& n = notes[noteCount++];
  n.sev = sev;
  va_list args;
  va_start(args, format);
  std::vsnprintf(n.text, sizeof(n.text), format, args);
  va_end(args);
}

std::int64_t mmToSteps(double mm, float stepsPerMm) {
  return std::llround(mm * (double)stepsPerMm);
}

double limitMasterRate(const std::int64_t steps[kAxisCount], double desiredMasterHz,
                       const Settings& s) {
  std::int64_t master = 0;
  for (int i = 0; i < kAxisCount; ++i) master = std::max(master, absll(steps[i]));
  if (master == 0) return 0.0;
  double rate = std::min<double>(desiredMasterHz, s.maxRateHz);
  for (int i = 0; i < kAxisCount; ++i) {
    if (steps[i] == 0) continue;
    const double cap = axisLimitHz(i, s) * (double)master / (double)absll(steps[i]);
    rate = std::min(rate, cap);
  }
  return std::max(rate, 1.0);
}

double rapidMasterRate(const std::int64_t steps[kAxisCount], const Settings& s) {
  return limitMasterRate(steps, s.maxRateHz, s);
}

double wormPassX(const Plan& plan, int pass) {
  const int i = std::max(1, std::min(pass, (int)plan.passes));
  return plan.xTopMm - i * plan.passDepthMm;
}

Plan makePlan(const Tool& tool, const Job& job, const Settings& settings) {
  Plan p;
  p.type = job.type;
  if (job.type == JobType::Gear) planGear(p, tool, job, settings);
  else planWorm(p, tool, job, settings);
  return p;
}

}  // namespace Hob
