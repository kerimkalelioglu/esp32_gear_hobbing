#pragma once
// UP / OK / DOWN front buttons.
//  - UP and DOWN fire on press and auto-repeat while held (faster after a while).
//  - OK fires OkShort on release, or OkLong once when held for 800 ms.

#include <Arduino.h>

#include <cstdint>

namespace Buttons {

enum class Event : std::uint8_t { None, Up, Down, OkShort, OkLong };

void begin();

// Polls the buttons; call often (every few ms).
Event poll();

// How long the current UP/DOWN auto-repeat has been running (0 if none).
// Editors use it to grow the increment the longer a key is held.
std::uint32_t repeatHeldMs();

// True while any button is physically down (raw, no debounce).
bool anyRaw();

// Waits until every button is released, then clears pending state.
void waitRelease();

// Restarts the auto-repeat delay of a held UP/DOWN key. Call after a blocking
// action (a jog move) so the time it took does not count as holding the key.
void deferRepeat();

}  // namespace Buttons
