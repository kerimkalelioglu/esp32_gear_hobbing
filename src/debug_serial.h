#pragma once
// Serial test hooks (115200 baud). Harmless on the machine: nothing happens
// unless characters arrive on the USB serial port.
//   u / d / o / l : UP, DOWN, OK short, OK long
//   x             : STOP (any button during a job)
//   H             : toggle simulated homing (eval board without switches;
//                   off after every reset)
//   W<name> <size>\n + data : write a file to SD (4096-byte chunks, each acked\n//                   with "@@K", ends with "@@DONE <size> <crc32>")
//   L             : list SD root ("@@FILE name size" ... "@@END")
//   X<name>\n     : delete an SD file
//   G<name>\n     : read an SD file ("@@DATA <size>" + bytes)
//   R             : reboot
//   p             : screenshot, run-length encoded RGB565:
//                   "@@FRAME 320 240 <bytes>\n" + <bytes> of [count u8][rgb565 u16 LE]

#include <cstdint>

namespace DebugSerial {

// Reads pending characters. Returns an injected key: 'u','d','o','l' or 0.
// Handles 'p' itself and latches 'x' for stopPending().
char poll();

// True once after an 'x' arrived (also set by any injected key during a job).
bool stopPending();

void dumpFrame();

// Simulated homing: Motion::home() sets the reference without moving.
bool fakeHome();

}  // namespace DebugSerial
