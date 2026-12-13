// ESP32 gear hobbing controller: spur/helical gears with a hob, worms with a
// stationary thread tool. See SPEC.md.
//
// Arduino IDE: board "ESP32 Wrover Module", partition scheme "Default 4MB with
// spiffs" (has the OTA slots the SD firmware update needs).

#include <Arduino.h>

#include "src/app.h"
#include "src/board.h"
#include "src/buttons.h"
#include "src/fwupdate.h"
#include "src/gui.h"
#include "src/motion.h"
#include "src/storage.h"
#include "src/version.h"

// The anti-aliased rasterizer keeps its working buffers on the caller's stack;
// the default 8 KiB loop stack is not enough.
SET_LOOP_TASK_STACK_SIZE(32768);

void setup() {
  Board::safePins();  // STEP idle, DIR LOW before anything else
  Serial.begin(115200);
  Serial.println("\n[MAIN] Gear hobber v" FW_VERSION_STRING);

  Board::begin();
  Buttons::begin();
  Gui::Keys none;
  none.up = none.ok = none.down = nullptr;
  Gui::message("GEAR HOBBER", "FIRMWARE V" FW_VERSION_STRING "\nSTARTING...", Gui::Tone::Accent,
               none);

  Storage::begin();
  Motion::begin();
  Motion::configure(Storage::settings());

  if (FwUpdate::imagePresent()) FwUpdate::promptAndApply();
  delay(600);
}

void loop() { App::run(); }
