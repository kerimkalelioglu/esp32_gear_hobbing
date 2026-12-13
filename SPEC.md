# ESP32 Gear Hobbing Controller — Specification

Status: implemented (firmware 0.1.x) and in use on the author's machine.
Text shown on the screen is written as `code`.

---

## 1. Machine and hardware

### 1.1 Axes

| Axis | Function | Resolution | Travel / coordinate | Home |
|---|---|---|---|---|
| X | Centre distance (1 mm X = 2 mm work diameter) | 1600 steps/mm | 0 … 46.69 mm | at MAX (46.69), switch |
| Z | Feed along the face width | 1828.6 steps/mm | 0 … −55 mm | at 0, switch |
| B | Cutter spindle (hob / thread tool) | 1600 steps/rev | endless | none |
| C | Work spindle | 4800 steps/rev | endless | none |

- The X coordinate **is the distance between the cutter axis and the work axis**. X_MAX = 46.69 is the calibration of the author's machine. Plunging into the work decreases X.
- Z: home = 0, the work side is negative. Cutting runs away from home.

### 1.2 Pin map (IDC20)

| Function | GPIO | IDC pin |
|---|---|---|
| X STEP / DIR | 5 / 27 | 16 / 7 |
| Z STEP / DIR | 15 / 4 | 9 / 11 |
| B STEP / DIR | 22 / 23 | 20 / 19 |
| C STEP / DIR | 21 / 19 | 17 / 18 |
| X HOME | 35 | 10 (no internal pull-up → external 10k to 3V3 required) |
| Z HOME | 18 | 15 (internal pull-up) |
| Spare | 2, 12 | 12, 8 (both strapping pins: must not be pulled HIGH at reset) |
| Unusable | 16, 17 | 14, 13 (PSRAM on a WROVER, not connected) |

- Home switches are mechanical and close to GND (active LOW).
- DM542 drivers are wired **common anode** (PUL+/DIR+ → supply, PUL−/DIR− → GPIO). STEP idles HIGH and pulses LOW. X STEP was moved from IO12 to IO5 for this reason: the anode would pull IO12 HIGH at power-up and the board would not boot.
- ENABLE and the emergency stop are external hardware. The software does not know about them, so **every job starts with homing**.
- Buttons: UP (36), OK (39), DOWN (34). Display ILI9341 320×240, SD card (firmware updates and library export/import).

### 1.3 Speed / timing

| Parameter | Value |
|---|---|
| Step generation | 40 kHz timer (core 0), 25 µs pulse (DM542 min. 2.5 µs) |
| DIR setup | ≥ 5 µs (before STEP) |
| Acceleration (master axis) | 40000 steps/s² |
| X / Z max feed | 225 / 197 mm/min (≈ 6000 Hz) |
| B / C max speed | 750 / 250 rpm (20000 Hz; B at 500 rpm = 13333 Hz) |
| Master ceiling | 20000 Hz |
| Homing approach / slow release / initial back-off | 120 / 12 / 60 mm/min |

These values can be changed in the `Settings` menu in mm/min and rpm (the physical speed is kept when steps/mm change). The values above are the defaults.

---

## 2. Libraries (internal flash / NVS, no SD card needed)

`Settings > EXPORT LIBRARY` writes all tools and jobs to `LIBRARY.TXT` in the SD root. `IMPORT LIBRARY` reads that file back. The file is plain text: `[TOOL nn]` / `[JOB nn]` blocks, keys are the field names shown on screen, values as on screen (unit optional). An import replaces only the kinds present in the file (tools and/or jobs) entirely. Unreadable values are skipped, out-of-range values are clamped, and the first problem is shown on screen by name. Both directions ask for confirmation before overwriting.

### 2.1 Tool library — 20 entries

Each entry: `Name` (12 characters), `Type` = `HOB` or `THREAD`.

**HOB**

| Field | Range | Step |
|---|---|---|
| `Module` | 0.10 – 2.00 | 0.05 |
| `Outer dia` | 10.0 – 50.0 mm | 0.05 |
| `Lead angle` | 0.0 – 30.0° | 0.1 (information, used for the head angle) |
| `Starts` | 1 – 10 | 1 |
| `Hand` | RH / LH | |
| `B speed` | 100 – 500 rpm | 10 |
| `B dir` | CW / CCW | |
| `X offset` | −20.00 – +20.00 mm | 0.01 (normally 0 for a hob) |

**THREAD (stationary tool clamped to B)**

| Field | Range | Step |
|---|---|---|
| `X offset` | 0.00 – 40.00 mm | 0.01 (distance of the tool tip from the B axis) |
| `C dir` | CW / CCW | (work rotation that suits the tool's rake face) |

### 2.2 Job library — 20 entries

Each entry: `Name`, `Type` = `GEAR` or `WORM`. A job holds no tool data; the tool is chosen separately when running (see 4.0).

**GEAR (spur / helical, single pass)**

| Field | Range | Step |
|---|---|---|
| `Module` (normal) | 0.10 – 2.00 | 0.05 |
| `Teeth` | 6 – 200 | 1 |
| `Helix` | 0.0 – 30.0° | 0.5 |
| `Hand` | RH / LH (ignored when helix is 0) | |
| `Face width` | 1.0 – 50.0 mm | 0.1 |
| `Z ref` | 0.00 – −55.00 mm | 0.01 |
| `Z feed` | 0.01 – 1.00 mm / work rev | 0.01 |

`Z ref`: the Z reading when the hob axis is aligned with the home-side face of the blank (read on the Jog screen, entered by hand).

**WORM (multi-pass)**

| Field | Range | Step |
|---|---|---|
| `Module` (axial) | 0.10 – 2.00 | 0.05 |
| `Starts` | 1 – 6 | 1 |
| `Pitch dia` | 3.0 – 60.0 mm | 0.05 |
| `Length` | 1.0 – 50.0 mm | 0.1 |
| `Hand` | RH / LH | |
| `Passes` | 1 – 50 | 1 |
| `C speed` | 1 – 60 rpm | 1 |
| `Z ref` | 0.00 – −55.00 mm | 0.01 |

`Z ref`: the Z reading when the tool tip is aligned with the home-side end of the blank.
Starts are limited to 1–6 so that 4800 steps divide exactly (indexing without error).

---

## 3. Calculations

Common: pressure angle 20°, addendum `m`, dedendum `1.25·m`, total depth `h = 2.25·m`.

### 3.1 GEAR

```
β   = helix,  γ = hob lead angle,  m = work module,  z = teeth,  k = hob starts
D   = hob outer dia,  Xo = tool X offset,  b = face width,  f = Z feed

mt  = m / cos β                       (transverse module)
d   = mt · z                          (pitch diameter)
da  = d + 2m                          → MIN STOCK DIA
df  = d − 2.5m                        (root diameter)
X_cut = Xo + D/2 + df/2               (cutting position)

Lz  = sqrt(h · (D − h)) / cos(η) + 1.0 mm      (approach/overrun, η = head angle)
Z_start = Z_ref + Lz
Z_end   = Z_ref − b − Lz
Ztrav   = Z_start − Z_end = b + 2·Lz

η (head angle, information):  same hand → β − γ ;  opposite hand → β + γ ;  spur → γ
                              (shown on screen together with its direction)

N_C   = Ztrav / f                     (work revolutions)
N_B   = N_C · z / k                   (hob revolutions)
ΔC    = ± Ztrav · sin β / (π · m · z) (helical differential, revolutions)
C_tot = N_B · k / z + ΔC
Time  = N_B / B_rpm
MIN STOCK LENGTH = b
```

**Integer steps:** the B step count is rounded to a multiple of `z`. The indexing part `C = B · 3k / z` is then an integer, so no error accumulates in the tooth spacing. The differential part is added separately.

### 3.2 WORM

```
m = axial module,  k = starts,  d1 = pitch dia,  L = length,  N = passes,  Xo = tool X offset

pz  = π · m · k                       (lead, Z per C revolution)
γ   = atan(k · m / d1)                → LEAD ANGLE (for setting the tool, information)
da1 = d1 + 2m                         → MIN STOCK DIA (the blank is assumed turned to this)
df1 = d1 − 2.5m
dh  = 2.25m / N                       (depth per pass, constant)
X_i = Xo + da1/2 − i·dh   (i = 1..N),  X_N = Xo + df1/2
X_safe = Xo + da1/2 + 1.0 mm          (retract between passes)

Z_start = Z_ref + R,  Z_end = Z_ref − L − R      (R = thread runout, default 2.0 mm)
ΔC_pass = (Z_start − Z_end) / pz      (C revolutions per pass)

C_max_rpm = Z_max_speed · 60 / pz     → a higher C speed is reduced automatically and shown
MIN STOCK LENGTH = L
```

### 3.3 Checks before start

**Errors (START disabled):**
- Tool type does not suit the job (GEAR job + THREAD tool, or WORM job + HOB tool).
- `X_cut` / `X_i` / `X_safe` outside 0 … 46.69.
- `Z_start > 0` or `Z_end < −55` (not enough travel).

**Warnings (yellow; START needs a second confirmation):**
- Hob module ≠ job module (e.g. a 0.7 module hob on a 0.5 module job).
- B or C speed was reduced automatically because of the step rate ceiling (new value shown).

---

## 4. Workflows

### 4.0 Running

`Run Job` → choose tool → choose job → SUMMARY (calculations + checks) → START.
The last tool and job are remembered; the cursor starts on them next time.

### 4.1 GEAR (single pass)

1. Home X, home Z
2. Rapid Z → `Z_start`
3. Rapid X → `X_cut`
4. **Synchronized move:** Z → `Z_end`, B → `N_B` revolutions, C → `C_tot` revolutions. One coordinated move; the ratio holds during the ramps.
5. Rapid X → X_MAX
6. Rapid Z → 0

### 4.2 WORM (multi-pass, like single-point threading on a lathe)

```
Home X, Home Z
for each start s = 0..k−1:
    for pass i = 1..N, then once more i = N (spring pass):
        Rapid Z → Z_start   (C turns forward at the same time to reach the phase point)
        Rapid X → X_i
        Synchronized: Z → Z_end, C += ΔC_pass
        Rapid X → X_safe
    C += 1/k revolution    (index to the next start)
Rapid X → X_MAX, Rapid Z → 0
```

- B stays locked and energized; it never turns.
- C **never reverses**. Every pass enters at the same phase from the same direction, so the C and Z backlash is the same on every pass and the thread does not double.
- Cutting direction: C's direction is fixed by the tool's rake face, so the Z direction sets the hand (as on a lathe). RH + C CW → Z−. LH or C CCW → Z+ (shown as a note on the summary). The return stroke happens with X at the safe distance.
- Z enters every pass with a 1 mm pre-approach in the cutting direction, so the Z backlash stays on the same side.

### 4.3 While running

- The screen shows the phase (`HOMING`, `PASS 3/9`, `START 1/2`), axis positions, progress and remaining time.
- **OK = STOP:** ramps down, retracts X to a safe position, cancels the job.
- After an external emergency stop the position is invalid. A new job starts with homing anyway.

---

## 5. Menu tree (3 buttons: UP / OK / DOWN)

```
MAIN
├── Run Job        → tool list → job list → SUMMARY → START / Back
│                       SUMMARY: min stock dia, min stock length,
│                                head angle / lead angle, X target(s),
│                                Z range, passes, speeds, est. time, warnings
├── Jobs           → 20 slots → Edit / Copy / Delete
│                       Edit: Name, Type, parameters, Save / Back
├── Tools          → 20 slots → Edit / Copy / Delete
├── Jog            → choose axis (X/Z/B/C), step (0.01/0.1/1/10), live position,
│                    Home X, Home Z
└── Settings       → machine constants, speeds/acceleration, X max, Z travel,
                     thread runout, X safe clearance,
                     calibration: X/Z/B/C dir invert, C sync invert, helix sign invert,
                     library export/import, firmware version, factory reset
```

- **Number editing:** UP/DOWN increase/decrease the value. Holding a button repeats and accelerates. OK confirms.
- **Name entry:** UP/DOWN choose the character (A–Z 0–9 space - . /), OK moves to the next character, **OK long press (1 s)** finishes the name.
- **Calibration flags:** a direction or sign error found on the first cut is fixed in Settings without rebuilding the firmware.

---

## 6. Software architecture

- **Motion core (core 0):** hardware timer interrupt. Bresenham distribution with a linear ramp: the four axes run as one coordinated move and keep their ratio during the ramps. GPIOs are driven directly through registers.
- **UI, menus, calculations (core 1).** WiFi and Bluetooth are off.

| Module | Function |
|---|---|
| `pins.h`, `board` | Pin map, safe pin state at power-up |
| `stepcore.h`, `motion` | Timer interrupt, ramp, Bresenham, homing |
| `calc` | GEAR/WORM calculations, plain C++, unit-tested on the PC |
| `runner` | Job sequencer, stop handling |
| `storage` | NVS: settings, 20 tools, 20 jobs, format versions |
| `app`, `gui` | Screens and menus |
| `display`, `stencilgfx` | ILI9341 driver, anti-aliased vector renderer, fonts |
| `fwupdate` | Firmware update from SD (`fw_v*.bin`) |
| `debug_serial` | Serial test hooks (key injection, screenshots, SD file transfer) |
| `bootloader/` | Separate one-time SD installer sketch |

---

## 7. Design decisions

1. A name entry ends with a long OK press.
2. Worm starts are limited to 1–6.
3. Tools and jobs are independent; both are chosen when running. A module mismatch gives a warning.
4. All blanks arrive pre-turned (gear: `da`, worm: `da1`).
5. The helical approach length (`Lz`) is approximate; check it by eye on the first cut.
6. Synchronization direction and helix sign are verified together on the first cut and flipped in Settings if needed.
