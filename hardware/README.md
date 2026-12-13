# Hardware

Electrical and mechanical design files of the controller and the machine.

Licensed under [CERN-OHL-S v2](LICENSE).

> **TODO:** add files and describe them

Suggested layout:

```
hardware/
  pcb/         controller board: schematic (PDF), Gerber files, BOM
  wiring/      wiring diagram: board, DM542 drivers, home switches, power, E-stop
  mechanics/   STEP files and drawings of the machine
  bom.md       bill of materials with sources / part numbers
```

Notes for the controller board (v1.12):

- GPIO16/17 reach the IDC20 header (pins 14/13) but are unusable on an ESP32-WROVER
  (PSRAM). Do not route signals to them.
- GPIO12 must not be pulled HIGH at reset (flash voltage strap). With common-anode
  driver wiring no STEP or DIR signal may sit on GPIO12.
- The X home switch on GPIO35 needs an external 10k pull-up to 3V3.

The pin map is in [SPEC.md, section 1.2](../SPEC.md#12-pin-map-idc20).
