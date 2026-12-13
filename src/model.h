#pragma once
// Plain data model shared by the firmware and the host-side tests. No Arduino
// dependency here: everything in this header must compile with a desktop g++.

#include <cstdint>

namespace Hob {

constexpr int kAxisCount = 4;
enum Axis : std::uint8_t { AX_X = 0, AX_Z = 1, AX_B = 2, AX_C = 3 };

constexpr int kToolSlots = 20;
constexpr int kJobSlots = 20;
constexpr int kNameLen = 12;  // characters, excluding the terminator

enum class Hand : std::uint8_t { RH = 0, LH = 1 };
enum class Rot : std::uint8_t { CW = 0, CCW = 1 };
enum class ToolType : std::uint8_t { Hob = 0, Thread = 1 };
enum class JobType : std::uint8_t { Gear = 0, Worm = 1 };

// One cutter in the tool library. Only the fields of the active type are used.
struct Tool {
  std::uint8_t used = 0;
  ToolType type = ToolType::Hob;
  char name[kNameLen + 1] = "";
  // HOB
  float module = 0.5f;     // normal module of the hob
  float outerDia = 30.0f;  // mm
  float leadAngle = 3.0f;  // deg, information + head angle
  std::int32_t starts = 1;
  Hand hand = Hand::RH;
  std::int32_t bRpm = 200;
  Rot bDir = Rot::CW;
  // HOB + THREAD
  float xOffset = 0.0f;  // mm, added to the cutter radius (THREAD: tip radius)
  // THREAD
  Rot cDir = Rot::CW;  // work rotation that suits the tool's rake face
};

// One workpiece in the job library.
struct Job {
  std::uint8_t used = 0;
  JobType type = JobType::Gear;
  char name[kNameLen + 1] = "";
  // shared
  float module = 0.5f;  // GEAR: normal module, WORM: axial module
  Hand hand = Hand::RH;
  float zRef = -15.0f;  // mm, Z reading at the home-side face/end of the blank
  // GEAR
  std::int32_t teeth = 30;
  float helix = 0.0f;  // deg, 0..30
  float faceWidth = 10.0f;
  float zFeed = 0.10f;  // mm per work revolution
  // WORM
  std::int32_t starts = 1;
  float pitchDia = 10.0f;
  float length = 20.0f;
  std::int32_t passes = 10;
  std::int32_t cRpm = 30;
};

// Machine constants. Defaults mirror the proven Arduino controller.
struct Settings {
  float xStepsPerMm = 1600.0f;
  float zStepsPerMm = 1828.6f;
  float bStepsPerRev = 1600.0f;
  float cStepsPerRev = 4800.0f;
  float xMax = 46.69f;    // X home coordinate = maximum center distance
  float zTravel = 55.0f;  // Z runs 0 (home) .. -zTravel
  // Per-axis speed ceilings, for cuts and rapids alike, in user units so they
  // keep their meaning when steps/mm change. Defaults are the proven Arduino
  // step rates: X/Z 6000 Hz, B/C 20000 Hz (500 rpm B = 13333 Hz).
  float xMaxFeed = 225.0f;  // mm/min (6000 Hz at 1600 st/mm)
  float zMaxFeed = 197.0f;  // mm/min (~6000 Hz at 1828.6 st/mm)
  float bMaxRpm = 750.0f;   // rpm (20000 Hz at 1600 st/rev)
  float cMaxRpm = 250.0f;   // rpm (20000 Hz at 4800 st/rev)
  std::int32_t maxRateHz = 20000;  // step generator ceiling (not in the menu)
  std::int32_t accel = 40000;      // master axis, steps/s^2
  // Homing speeds, mm/min, used on X and Z alike.
  float homeFast = 120.0f;    // approach to the switch
  float homeSlow = 12.0f;     // release from the switch: sets the reference
  float homeBackoff = 60.0f;  // initial back-off when already on the switch
  float threadRunout = 2.0f;  // mm beyond each end of a worm
  float xSafeClear = 1.0f;    // mm above stock radius between worm passes
  std::int32_t threadMaxRpm = 60;
  // Direction polarity per axis (X, Z, B, C), 1 = inverted.
  std::uint8_t dirInvert[kAxisCount] = {1, 1, 0, 0};
  // Calibration flips, verified on the first test cut.
  std::uint8_t invSync = 0;    // work rotation vs hob rotation
  std::uint8_t invHelix = 0;   // sign of the helical differential
  std::uint8_t invThread = 0;  // worm hand vs Z direction
  // Last selections in RUN JOB.
  std::int32_t lastTool = 0;
  std::int32_t lastJob = 0;

  // Step rate ceiling of one axis, Hz.
  double axisMaxHz(int axis) const {
    switch (axis) {
      case AX_X: return xMaxFeed * xStepsPerMm / 60.0;
      case AX_Z: return zMaxFeed * zStepsPerMm / 60.0;
      case AX_B: return bMaxRpm * bStepsPerRev / 60.0;
      default: return cMaxRpm * cStepsPerRev / 60.0;
    }
  }
  // Steps per mm of a linear axis (X or Z).
  double linearStepsPerMm(int axis) const { return axis == AX_X ? xStepsPerMm : zStepsPerMm; }
};

}  // namespace Hob
