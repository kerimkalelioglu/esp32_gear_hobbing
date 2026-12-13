#include "board.h"

#include <SD.h>
#include <SPI.h>

#include "pins.h"

namespace Board {
namespace {

HW::ILI9341Display g_display(SPI, Pins::TFT_CS, Pins::TFT_DC, Pins::TFT_RST);
bool g_sdReady = false;

void mountSd() {
  // Fast clock first, conservative fallback for long wires / old cards.
  g_sdReady = SD.begin(Pins::SD_CS, SPI, 16000000U);
  if (!g_sdReady) {
    SD.end();
    g_sdReady = SD.begin(Pins::SD_CS, SPI, 4000000U);
  }
}

}  // namespace

void safePins() {
  for (int i = 0; i < 4; ++i) {
    pinMode(Pins::STEP[i], OUTPUT);
    digitalWrite(Pins::STEP[i], Pins::stepIdleLevel());
    pinMode(Pins::DIR[i], OUTPUT);
    digitalWrite(Pins::DIR[i], LOW);
  }
}

void begin() {
  SPI.begin(Pins::SCK, Pins::MISO, Pins::MOSI);
  g_display.begin();
  Serial.printf("[HW] display: %s\n",
                g_display.usesPsramFrameBuffer() ? "PSRAM frame" : "tiles");

  mountSd();
  Serial.printf("[HW] SD: %s\n", g_sdReady ? "ready" : "not present");
}

HW::ILI9341Display& display() { return g_display; }
bool sdReady() { return g_sdReady; }

bool sdRetry() {
  if (g_sdReady && SD.cardType() != CARD_NONE) return true;
  SD.end();
  mountSd();
  return g_sdReady;
}

}  // namespace Board
