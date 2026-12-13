#pragma once
// Gear and worm geometry plus the motion plan derived from it. Pure C++ so the
// host tests can check every number the machine will use.

#include <cstdint>

#include "model.h"

namespace Hob {

enum class Sev : std::uint8_t { Info, Warn, Error };

struct Note {
  Sev sev = Sev::Info;
  char text[48] = "";
};

struct Plan {
  JobType type = JobType::Gear;

  // Findings. Any Error blocks START; any Warn needs a second confirmation.
  static constexpr int kMaxNotes = 10;
  Note notes[kMaxNotes];
  int noteCount = 0;
  int errors = 0;
  int warnings = 0;

  // Values shown on the summary screen (mm / deg / min / rpm).
  double minStockDia = 0, minStockLen = 0, depth = 0;
  double headAngle = 0;  // GEAR: hob head setting
  double leadAngle = 0;  // WORM: thread lead angle for the tool holder
  double lead = 0;       // WORM: axial advance per work revolution
  double xTarget = 0;    // GEAR: cutting X / WORM: final-pass X
  double xSafe = 0;      // WORM: retract X between passes
  double zStart = 0, zEnd = 0;
  double rpmRequested = 0, rpm = 0;  // GEAR: B rpm / WORM: C rpm
  double estMinutes = 0;

  // ---- GEAR motion (steps) ----
  std::int64_t xCutSteps = 0;
  std::int64_t zStartSteps = 0, zEndSteps = 0;
  std::int64_t bMoveSteps = 0;  // relative, signed
  std::int64_t cMoveSteps = 0;  // relative, signed (indexing + differential)
  double cutMasterHz = 0;       // master step rate of the synchronized move

  // ---- WORM motion (steps) ----
  std::int32_t passes = 0;      // depth passes, a spring pass is added after
  std::int32_t starts = 0;
  double xTopMm = 0;            // X where the tool just touches the stock OD
  double passDepthMm = 0;       // constant X infeed per pass
  std::int64_t xSafeSteps = 0;
  std::int64_t zPreSteps = 0;   // backlash pre-approach point before Z start
  std::int8_t zCutDir = -1;     // -1: cut toward Z-, +1: toward Z+
  std::int8_t cSign = 1;        // work rotation sign (never reverses)
  std::int64_t cPassSteps = 0;  // |C| advance during one cut pass
  std::int64_t cIndexSteps = 0; // |C| advance between starts
  std::int64_t cRevSteps = 0;   // C steps per work revolution
  double wormCutMasterHz = 0;
  double wormReturnMasterHz = 0;

  void add(Sev sev, const char* format, ...);
  bool startAllowed() const { return errors == 0; }
};

// Builds the plan. Never throws, never divides by zero: invalid input becomes
// an Error note. The tool/job type mismatch is an Error too.
Plan makePlan(const Tool& tool, const Job& job, const Settings& settings);

// X (mm) for depth pass i, 1..passes; pass > passes clamps to the final depth.
double wormPassX(const Plan& plan, int pass);

// Highest master step rate that keeps every axis inside its own limit while the
// axes move the given (relative) step counts together.
double limitMasterRate(const std::int64_t steps[kAxisCount], double desiredMasterHz,
                       const Settings& settings);

// Master step rate for a rapid move of the given relative step counts.
double rapidMasterRate(const std::int64_t steps[kAxisCount], const Settings& settings);

std::int64_t mmToSteps(double mm, float stepsPerMm);

}  // namespace Hob
