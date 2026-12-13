#pragma once
// Step generation for the four axes.
//
// A hardware timer on core 0 ticks at 40 kHz. Each tick advances a linear
// velocity ramp and a phase accumulator (DDA); every accumulator overflow is
// one master step, which a Bresenham distributor hands to the axes. All axes
// therefore move in a fixed ratio for the whole move, ramps included: this is
// what keeps B, C and Z locked together during a cut. The step pins stay HIGH
// for one tick (25 us), the DIR pins are set before the move starts.

#include <Arduino.h>

#include <cstdint>

#include "model.h"

namespace Motion {

constexpr std::uint32_t kTickHz = 40000;
constexpr double kMaxMasterHz = kTickHz / 2.0;  // one step per two ticks

void begin();

// Applies direction polarity from the settings (call after settings change).
void configure(const Hob::Settings& settings);

// Starts a coordinated move to the absolute targets (steps). Returns false if
// nothing has to move. Not blocking; check busy().
bool start(const std::int64_t target[Hob::kAxisCount], double masterHz,
           double accelStepsPerS2);
bool busy();

// Controlled stop: the running move decelerates and ends early.
void requestStop();
bool stopRequested();

// 0..1 progress of the running (or last) move.
float progress();

std::int64_t position(int axis);
void setPosition(int axis, std::int64_t steps);

// Home switch state, true = pressed.
bool homePressed(int axis);

// Foreground homing (X toward +, Z toward +; both switches sit at the home
// end). Polls `abortCheck` between steps; returns false on abort or when the
// switch is not found within the travel + 5 mm.
using AbortCheck = bool (*)();
bool home(int axis, const Hob::Settings& settings, AbortCheck abortCheck);

}  // namespace Motion
