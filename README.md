# ESP32 Gear Hobbing Controller

A standalone controller for a small gear hobbing machine, built on an ESP32. It cuts **spur and
helical gears** with a hob and **worms** with a single-point thread tool, using four stepper axes
and a 320×240 display with three buttons. No PC and no G-code are needed at the machine.

You enter the tool and the gear (module, teeth, helix angle, face width…); the controller works out
the geometry, checks that the job fits the machine, and runs the cut with the hob spindle, the work
spindle and the feed axis locked together electronically.

> **TODO:** photo of the machine, short video of a cut

## Screenshots

Taken from the controller over USB serial with [`tools/hmi.ps1`](tools/hmi.ps1): a module 0.5,
30-tooth spur gear cut with a single-start hob, and a module 0.5 single-start worm cut with a thread
tool.

| Main menu | Job summary |
|---|---|
| ![Main menu](docs/images/main_menu.png) | ![Summary: stock size, head angle, depth](docs/images/summary.png) |
| **Summary, ready to start** | **Hobbing** |
| ![Summary: X cut, Z range, speeds, time, START](docs/images/summary_start.png) | ![Running: B and C locked at 30:1 while Z feeds](docs/images/hobbing.png) |
| **Worm summary** | **Worm passes** |
| ![Worm summary: thread direction, stock size, lead angle](docs/images/worm_summary.png) | ![Worm summary: lead, depth per pass, passes, X targets](docs/images/worm_passes.png) |
| **Tool library** | **Editing a tool** |
| ![Tool library](docs/images/tools.png) | ![Editing the module of a hob](docs/images/tool_edit.png) |
| **Jog / home** | **Settings** |
| ![Jog and homing](docs/images/jog.png) | ![Machine settings](docs/images/settings.png) |

## Features

- **Spur and helical gears** in a single pass with a hob: indexing ratio and helical differential
  computed from the tool and the job, integer step ratios so the tooth spacing never drifts
- **Worms** in multiple passes with a stationary thread tool, like single-point threading on a lathe:
  1–6 starts, constant depth per pass plus a spring pass, the work spindle never reverses
- **Electronic gearbox:** X, Z, B and C run as one coordinated move from a 40 kHz step generator;
  the axis ratios hold during acceleration and deceleration too
- **Summary before every job:** minimum stock diameter and length, hob head angle or thread lead
  angle, X targets, Z range, speeds and estimated time; errors block the start, warnings need a
  second confirmation
- **Libraries** of 20 tools and 20 jobs in internal flash; export to / import from `LIBRARY.TXT`
  on the SD card for editing on a PC
- **Jog** screen for setting up, homing on X and Z
- **Calibration flags** in Settings for direction and sign (sync, helix, thread hand), so a wrong
  direction found on the first cut is fixed without rebuilding the firmware
- **Firmware update from the SD card**, with a one-time SD installer for blank boards
- **Serial test hooks:** inject button presses, take screenshots, copy files to the SD card over USB

## How it works

| Axis | Function | Default resolution |
|---|---|---|
| X | Centre distance between cutter and work (home at maximum) | 1600 steps/mm |
| Z | Feed along the face width (home at 0, work side negative) | 1828.6 steps/mm |
| B | Cutter spindle | 1600 steps/rev |
| C | Work spindle | 4800 steps/rev |

All machine constants (resolutions, travel, speeds, acceleration, homing speeds, directions) can be
changed in the Settings menu. The formulas, the job sequences and the menu tree are described in
[SPEC.md](SPEC.md).

## Hardware

- ESP32-WROVER module on a custom controller board
- ILI9341 320×240 SPI display, SD card slot, three push buttons (UP / OK / DOWN)
- Four DM542 stepper drivers (or similar), wired common anode
- Mechanical home switches on X and Z
- **External** emergency stop and driver enable circuit – the firmware does not monitor them

The pin map is in [SPEC.md, section 1.2](SPEC.md#12-pin-map-idc20).

> **TODO:** schematic, wiring diagram, bill of materials, mechanical drawings and photos of the
> machine

Design files will go in [`hardware/`](hardware/).

## Installation

### Pre-built firmware

Download `fw_v<version>.bin` from the [Releases](../../releases) page.

- **Board already running this firmware:** copy the file to the root of the SD card and power the
  board; it asks before installing.
- **Blank board:** upload [`bootloader/bootloader.ino`](bootloader/bootloader.ino) once with the
  Arduino IDE (board *ESP32 Wrover Module*, partition scheme *Default 4MB with spiffs*), then put
  the firmware file on the SD card and power the board.

### Building from source

Requires [arduino-cli](https://arduino.github.io/arduino-cli/) with the ESP32 Arduino core
(tested with 4.0.0), and optionally g++ for the host tests.

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1
```

The script runs the host tests, compiles the firmware and writes `firmware\fw_v<version>.bin`.
To build in the Arduino IDE instead, open `Esp32_Gear_Hobbing.ino` and select board
*ESP32 Wrover Module* and partition scheme *Default 4MB with spiffs* (the SD update needs the OTA
slots, so do not use *Huge APP (No OTA)*).

### Tests

`tests/` contains host-side tests for the gear and worm calculations (`calc`) and the step
generator logic (`stepcore`). They run on a PC with g++ and are part of `build.ps1`.

## Usage

1. **Settings:** enter the steps/mm, travel and speeds of your machine. Leave the calibration flags
   off for now.
2. **Tools:** add your hob (module, outer diameter, lead angle, starts, hand, speed) or thread tool.
3. **Jobs:** add the gear or worm. `Z ref` is the Z reading with the cutter aligned to the
   home-side face of the blank – read it on the **Jog** screen.
4. **Run Job:** choose the tool and the job, check the summary, press START. The machine homes X
   and Z first, then cuts. **OK stops** the job at any time: it ramps down and retracts X.
5. **First cut:** check the rotation and helix directions on a test piece. If one is wrong, flip
   it in Settings (FLIP C SYNC, FLIP HELIX, FLIP THREAD HAND).

Buttons: UP/DOWN move and change values (hold to repeat), OK selects; a long OK press (1 s)
finishes a name.

## Safety

This firmware drives a machine tool. It has **no emergency stop input** of its own: fit a hardware
emergency stop that removes motor power, and keep a hand near it on every first run. After an
emergency stop the position is lost; every job starts with homing anyway. Check the summary screen
before you press START.

## Project status and support

I built this for my own workshop, where it runs my gear hobbing machine, and share it as it is, in
the hope that it is useful to others. **There is no support or warranty of any kind.** Issues and
pull requests are welcome, but I may not be able to answer or merge them.

## License

Copyright (C) 2026 kerimkalelioglu

- Software (everything outside `hardware/`): [GNU GPL v3.0](LICENSE)
- Hardware designs in `hardware/`: [CERN-OHL-S v2](hardware/LICENSE)

Both are reciprocal licences: you may use, modify and sell this work, but if you distribute a
modified version you must publish its source / design files under the same licence.

Third-party components (vector renderer, Inter font) are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
