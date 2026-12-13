#pragma once
// Executes a validated plan on the machine (SPEC.md section 4).

#include "calc.h"
#include "model.h"

namespace Runner {

enum class Result : std::uint8_t { Done, Stopped, HomeFailed };

Result run(const Hob::Tool& tool, const Hob::Job& job, const Hob::Plan& plan);

// Homes X then Z with a progress screen. Any button aborts.
bool homeAll();
bool homeAxis(int axis);

// True once X and Z have been homed since power-up (and not invalidated).
bool homed();
void invalidateHome();

}  // namespace Runner
