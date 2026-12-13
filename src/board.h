#pragma once
// Display, SD card and safe pin state at power-up.

#include "display.h"

namespace Board {

// Drives every STEP line to its idle level and DIR LOW first thing, before anything slow happens.
void safePins();

void begin();
HW::ILI9341Display& display();
bool sdReady();
// Mounts the card again if it was missing at boot (inserted later). Returns sdReady().
bool sdRetry();

}  // namespace Board
