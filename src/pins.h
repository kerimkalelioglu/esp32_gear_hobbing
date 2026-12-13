#pragma once
// Board wiring (main_board_v1.12, IDC20 "GPIO" connector). See SPEC.md 1.2.
// GPIO16/17 are wired to the IDC but unusable on a WROVER (PSRAM).

namespace Pins {

// TFT / SD on the shared SPI bus
constexpr int TFT_CS = 13;
constexpr int TFT_DC = 33;
constexpr int TFT_RST = -1;
constexpr int SD_CS = 14;
constexpr int SCK = 26;
constexpr int MISO = 25;
constexpr int MOSI = 32;

// Front buttons (input-only pins, external 10k pull-ups, active LOW)
constexpr int BTN_UP = 36;
constexpr int BTN_OK = 39;
constexpr int BTN_DOWN = 34;

// DM542 drivers, common-anode wiring (PUL+/DIR+ to the supply, PUL-/DIR- to
// the GPIO): a LOW output lights the opto, so STEP idles HIGH and pulses LOW.
// X STEP is on GPIO5 (IDC 16), not GPIO12: GPIO12 is the flash-voltage strap
// and the anode pull-up would hold it HIGH at reset, so the board would not boot.
constexpr bool STEP_ACTIVE_LOW = true;
constexpr int STEP[4] = {5, 15, 22, 21};  // X, Z, B, C
constexpr int DIR[4] = {27, 4, 23, 19};   // X, Z, B, C

inline int stepIdleLevel() { return STEP_ACTIVE_LOW ? 1 : 0; }

// Mechanical home switches to GND. GPIO35 has no internal pull-up:
// fit a 10k pull-up to 3V3 on the switch side.
constexpr int HOME_X = 35;
constexpr int HOME_Z = 18;

// Spare: GPIO2 (strapping, keep LOW at reset), GPIO12 (IDC 8, strapping, must
// not be pulled HIGH at reset).

}  // namespace Pins
