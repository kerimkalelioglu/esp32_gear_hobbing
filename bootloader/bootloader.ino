/*
 * bootloader.ino - SD card firmware installer (bootstrap)
 * =======================================================
 *
 * PURPOSE
 * A one-time helper that installs the gear hobbing firmware on a new or blank
 * ESP32 WROVER board without flashing the main firmware over USB. Upload this
 * sketch once with the Arduino IDE; that upload places the bootloader, the OTA
 * partition table and this small installer. After that, put fw_v*.bin
 * (e.g. fw_v0_1_4.bin) on the SD card and power the board: the installer writes
 * the image to the free OTA slot, verifies it and restarts into the firmware.
 *
 * ARDUINO IDE SETTINGS (first USB upload)
 *   - Board: "ESP32 Wrover Module" (WROVER boards with PSRAM)
 *   - Partition Scheme: DEFAULT ("Default 4MB with spiffs"). It has the OTA
 *     slots (app0/app1). Do NOT select "Huge APP (No OTA)": the SD update
 *     would not work.
 *
 * USAGE
 *   1. Upload this sketch with the Arduino IDE. The screen shows
 *      "INSTALL FIRMWARE" and waits for an SD card.
 *   2. Copy the firmware image to the root of a FAT32 SD card as
 *      fw_v<version>.bin.
 *   3. Insert the card and power the board. The installer finds the file,
 *      shows it, flashes it, verifies it and restarts into the firmware.
 *      Progress is shown on the screen and on USB serial (115200).
 *
 * SAFETY
 *   - Never drives a motor: STEP pins stay idle (HIGH), DIR pins LOW.
 *   - Size and the 0xE9 ESP32 image magic byte are checked before writing.
 *   - The new image goes to the OTHER OTA slot and boot is switched to it only
 *     if the MD5 check passes. A partial or corrupt write cannot brick the board.
 *
 * The pins must match src/pins.h exactly.
 */

#include <SPI.h>
#include <SD.h>
#include <Update.h>

// --- Pins (match src/pins.h) ---
static constexpr int TFT_CS  = 13;
static constexpr int TFT_DC  = 33;
static constexpr int SD_CS   = 14;
static constexpr int SCK_PIN  = 26;
static constexpr int MISO_PIN = 25;
static constexpr int MOSI_PIN = 32;
// Stepper STEP/DIR pins (X, Z, B, C), same as src/pins.h. No motor steps
// during the installation.
// Common-anode drivers: STEP pins are held HIGH (opto off), DIR pins LOW.
static constexpr int STEP_PINS[] = {5, 15, 22, 21};
static constexpr int DIR_PINS[] = {27, 4, 23, 19};

static constexpr uint32_t SD_FAST_HZ  = 16000000U;
static constexpr uint32_t SD_SLOW_HZ  = 4000000U;
static constexpr uint32_t TFT_HZ      = 40000000U;

static constexpr uint32_t kMinImageBytes = 0x1000;  // 4 KiB lower limit
static constexpr int kEspImageMagic = 0xE9;         // ESP32 application image magic

// ======================= Minimal ILI9341 text driver ======================
// Same init sequence as the firmware's src/display.cpp. Its only job is to
// draw a few lines of status text; kept separate and small so the installer
// does not depend on the StencilGfx renderer.

static constexpr int TFT_W = 320;
static constexpr int TFT_H = 240;

// RGB565 colours
static constexpr uint16_t C_BLACK  = 0x0000;
static constexpr uint16_t C_WHITE  = 0xFFFF;
static constexpr uint16_t C_CYAN   = 0x07FF;
static constexpr uint16_t C_YELLOW = 0xFFE0;
static constexpr uint16_t C_GREEN  = 0x07E0;
static constexpr uint16_t C_RED    = 0xF800;
static constexpr uint16_t C_GREY   = 0xC618;

// 5x7 font, ASCII 0x20..0x7E (glcdfont). 5 columns per character; bit0 of a
// column byte is the top row.
static const uint8_t kFont5x7[][5] = {
  {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00},
  {0x14,0x7F,0x14,0x7F,0x14}, {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62},
  {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00}, {0x00,0x1C,0x22,0x41,0x00},
  {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
  {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00},
  {0x20,0x10,0x08,0x04,0x02}, {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00},
  {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31}, {0x18,0x14,0x12,0x7F,0x10},
  {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
  {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00},
  {0x00,0x56,0x36,0x00,0x00}, {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14},
  {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06}, {0x32,0x49,0x79,0x41,0x3E},
  {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
  {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01},
  {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00},
  {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40},
  {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
  {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46},
  {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F},
  {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63},
  {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
  {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04},
  {0x40,0x40,0x40,0x40,0x40}, {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78},
  {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20}, {0x38,0x44,0x44,0x48,0x7F},
  {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E},
  {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00}, {0x20,0x40,0x44,0x3D,0x00},
  {0x7F,0x10,0x28,0x44,0x00}, {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78},
  {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38}, {0x7C,0x14,0x14,0x14,0x08},
  {0x08,0x14,0x14,0x18,0x7C}, {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
  {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C}, {0x1C,0x20,0x40,0x20,0x1C},
  {0x3C,0x40,0x30,0x40,0x3C}, {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C},
  {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00}, {0x00,0x00,0x7F,0x00,0x00},
  {0x00,0x41,0x36,0x08,0x00}, {0x08,0x04,0x08,0x10,0x08},
};

static uint16_t g_pixbuf[20 * 28];  // one character at scale 4 at most

static void tftCmd(uint8_t c) {
  digitalWrite(TFT_DC, LOW);
  digitalWrite(TFT_CS, LOW);
  SPI.transfer(c);
  digitalWrite(TFT_CS, HIGH);
}
static void tftData(const uint8_t* d, size_t n) {
  digitalWrite(TFT_DC, HIGH);
  digitalWrite(TFT_CS, LOW);
  SPI.writeBytes(d, n);
  digitalWrite(TFT_CS, HIGH);
}
static void tftData1(uint8_t d) { tftData(&d, 1); }

static void tftInit() {
  pinMode(TFT_CS, OUTPUT);
  pinMode(TFT_DC, OUTPUT);
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(TFT_DC, HIGH);
  SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN);

  SPI.beginTransaction(SPISettings(TFT_HZ, MSBFIRST, SPI_MODE0));
  tftCmd(0x01);  // software reset
  SPI.endTransaction();
  delay(150);

  SPI.beginTransaction(SPISettings(TFT_HZ, MSBFIRST, SPI_MODE0));
  tftCmd(0x28);
  tftCmd(0xEF); { const uint8_t d[]={0x03,0x80,0x02}; tftData(d,3); }
  tftCmd(0xCF); { const uint8_t d[]={0x00,0xC1,0x30}; tftData(d,3); }
  tftCmd(0xED); { const uint8_t d[]={0x64,0x03,0x12,0x81}; tftData(d,4); }
  tftCmd(0xE8); { const uint8_t d[]={0x85,0x00,0x78}; tftData(d,3); }
  tftCmd(0xCB); { const uint8_t d[]={0x39,0x2C,0x00,0x34,0x02}; tftData(d,5); }
  tftCmd(0xF7); tftData1(0x20);
  tftCmd(0xEA); { const uint8_t d[]={0x00,0x00}; tftData(d,2); }
  tftCmd(0xC0); tftData1(0x23);
  tftCmd(0xC1); tftData1(0x10);
  tftCmd(0xC5); { const uint8_t d[]={0x3E,0x28}; tftData(d,2); }
  tftCmd(0xC7); tftData1(0x86);
  tftCmd(0x36); tftData1(0xE8);   // MADCTL: landscape MX|MY|MV|BGR
  tftCmd(0x37); tftData1(0x00);
  tftCmd(0x3A); tftData1(0x55);   // 16-bit RGB565
  tftCmd(0xB1); { const uint8_t d[]={0x00,0x18}; tftData(d,2); }
  tftCmd(0xB6); { const uint8_t d[]={0x08,0x82,0x27}; tftData(d,3); }
  tftCmd(0xF2); tftData1(0x00);
  tftCmd(0x26); tftData1(0x01);
  { const uint8_t d[]={0x0F,0x31,0x2B,0x0C,0x0E,0x08,0x4E,0xF1,0x37,0x07,0x10,0x03,0x0E,0x09,0x00};
    tftCmd(0xE0); tftData(d,sizeof(d)); }
  { const uint8_t d[]={0x00,0x0E,0x14,0x03,0x11,0x07,0x31,0xC1,0x48,0x08,0x0F,0x0C,0x31,0x36,0x0F};
    tftCmd(0xE1); tftData(d,sizeof(d)); }
  tftCmd(0x11);  // sleep out
  SPI.endTransaction();
  delay(150);
  SPI.beginTransaction(SPISettings(TFT_HZ, MSBFIRST, SPI_MODE0));
  tftCmd(0x29);  // display on
  SPI.endTransaction();
  delay(150);
}

static void tftWindow(int x, int y, int w, int h) {
  const uint16_t x2 = x + w - 1, y2 = y + h - 1;
  const uint8_t cols[] = {(uint8_t)(x>>8),(uint8_t)x,(uint8_t)(x2>>8),(uint8_t)x2};
  const uint8_t pages[] = {(uint8_t)(y>>8),(uint8_t)y,(uint8_t)(y2>>8),(uint8_t)y2};
  tftCmd(0x2A); tftData(cols,4);
  tftCmd(0x2B); tftData(pages,4);
  tftCmd(0x2C);
}

// Sends a block of pixels (native RGB565; writePixels byte-swaps) to the window.
static void tftBlit(int x, int y, int w, int h, const uint16_t* px) {
  SPI.beginTransaction(SPISettings(TFT_HZ, MSBFIRST, SPI_MODE0));
  tftWindow(x, y, w, h);
  digitalWrite(TFT_DC, HIGH);
  digitalWrite(TFT_CS, LOW);
  SPI.writePixels(px, (size_t)w * h * 2);
  digitalWrite(TFT_CS, HIGH);
  SPI.endTransaction();
}

static void tftFillRect(int x, int y, int w, int h, uint16_t color) {
  if (w <= 0 || h <= 0) return;
  SPI.beginTransaction(SPISettings(TFT_HZ, MSBFIRST, SPI_MODE0));
  tftWindow(x, y, w, h);
  digitalWrite(TFT_DC, HIGH);
  digitalWrite(TFT_CS, LOW);
  static uint16_t row[TFT_W];
  const int n = w < TFT_W ? w : TFT_W;
  for (int i = 0; i < n; ++i) row[i] = color;
  for (int r = 0; r < h; ++r) SPI.writePixels(row, (size_t)w * 2);
  digitalWrite(TFT_CS, HIGH);
  SPI.endTransaction();
}

static void tftFill(uint16_t color) { tftFillRect(0, 0, TFT_W, TFT_H, color); }

static void tftChar(int x, int y, char c, uint16_t fg, uint16_t bg, int scale) {
  if (c < 0x20 || c > 0x7E) c = '?';
  const uint8_t* g = kFont5x7[c - 0x20];
  const int w = 5 * scale, h = 7 * scale;
  for (int col = 0; col < 5; ++col) {
    const uint8_t bits = g[col];
    for (int row = 0; row < 7; ++row) {
      const uint16_t v = (bits & (1 << row)) ? fg : bg;
      for (int sy = 0; sy < scale; ++sy)
        for (int sx = 0; sx < scale; ++sx)
          g_pixbuf[(row * scale + sy) * w + (col * scale + sx)] = v;
    }
  }
  tftBlit(x, y, w, h, g_pixbuf);
}

static int textWidth(const char* s, int scale) {
  return (int)strlen(s) * 6 * scale - scale;  // 5 px + 1 px gap, no trailing gap
}

static void tftText(int x, int y, const char* s, uint16_t fg, uint16_t bg, int scale) {
  for (; *s; ++s) {
    tftChar(x, y, *s, fg, bg, scale);
    x += 6 * scale;
  }
}

static void tftTextCentered(int y, const char* s, uint16_t fg, uint16_t bg, int scale) {
  int x = (TFT_W - textWidth(s, scale)) / 2;
  if (x < 0) x = 0;
  tftText(x, y, s, fg, bg, scale);
}

// Standard screen: black background, "INSTALL FIRMWARE" title on top, status below.
static void screen(const char* line1, uint16_t c1, const char* line2, uint16_t c2) {
  tftFill(C_BLACK);
  tftTextCentered(30, "INSTALL FIRMWARE", C_CYAN, C_BLACK, 3);
  tftFillRect(20, 70, TFT_W - 40, 2, C_GREY);
  if (line1) tftTextCentered(110, line1, c1, C_BLACK, 2);
  if (line2) tftTextCentered(150, line2, c2, C_BLACK, 2);
}

static void progressScreen(const char* name, int pct) {
  static bool drawn = false;
  static int lastPct = -1;
  if (!drawn) {
    tftFill(C_BLACK);
    tftTextCentered(30, "INSTALLING", C_YELLOW, C_BLACK, 3);
    tftTextCentered(80, name, C_WHITE, C_BLACK, 2);
    tftFillRect(30, 130, TFT_W - 60, 30, C_GREY);
    tftFillRect(32, 132, TFT_W - 64, 26, C_BLACK);
    drawn = true;
    lastPct = -1;
  }
  if (pct != lastPct) {
    const int inner = TFT_W - 64;
    tftFillRect(32, 132, inner * pct / 100, 26, C_GREEN);
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", pct);
    tftFillRect(140, 180, 60, 20, C_BLACK);
    tftTextCentered(180, buf, C_WHITE, C_BLACK, 2);
    lastPct = pct;
  }
}

// ============================== SD / Update ===============================

static void forceOutputsSafe() {
  for (int pin : STEP_PINS) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
  }
  for (int pin : DIR_PINS) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
  }
}

static bool sdBeginRetry(uint32_t hz) {
  for (int attempt = 0; attempt < 3; ++attempt) {
    if (SD.begin(SD_CS, SPI, hz)) return true;
    SD.end();
    delay(100);
  }
  return false;
}

// tftInit has already driven the shared SPI bus; also send explicit wake-up
// clocks with both CS lines HIGH so the card reliably enters SPI mode.
static bool beginSD() {
  pinMode(SD_CS, OUTPUT);
  digitalWrite(SD_CS, HIGH);
  digitalWrite(TFT_CS, HIGH);
  delay(20);
  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  for (int i = 0; i < 16; ++i) SPI.transfer(0xFF);
  SPI.endTransaction();

  if (sdBeginRetry(SD_FAST_HZ)) { Serial.println("[BOOT] SD OK @ 16 MHz"); return true; }
  if (sdBeginRetry(SD_SLOW_HZ)) { Serial.println("[BOOT] SD OK @ 4 MHz (fallback)"); return true; }
  return false;
}

static String baseName(const String& p) {
  const int s = p.lastIndexOf('/');
  return s >= 0 ? p.substring(s + 1) : p;
}

// Finds the highest-named fw_v*.bin in the SD root.
static bool findImage(String& name) {
  File root = SD.open("/");
  if (!root) return false;
  String best;
  for (File e = root.openNextFile(); e; e = root.openNextFile()) {
    if (e.isDirectory()) continue;
    String n = baseName(String(e.name()));
    String lower = n; lower.toLowerCase();
    if (lower.startsWith("fw_v") && lower.endsWith(".bin")) {
      if (best.length() == 0 || n > best) best = n;
    }
  }
  root.close();
  if (best.length() == 0) return false;
  name = best;
  return true;
}

static bool imageValid(const String& path, uint32_t& sizeOut) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  const uint32_t size = (uint32_t)f.size();
  const int first = f.read();
  f.close();
  if (size < kMinImageBytes) { Serial.printf("[BOOT] Image too small (%u)\n", (unsigned)size); return false; }
  if (first != kEspImageMagic) { Serial.printf("[BOOT] Not a valid ESP32 image (0x%02X)\n", first & 0xFF); return false; }
  sizeOut = size;
  return true;
}

static void install(const String& name, uint32_t size) {
  const String path = "/" + name;
  File f = SD.open(path, FILE_READ);
  if (!f) { screen("FILE OPEN ERROR", C_RED, name.c_str(), C_WHITE); return; }

  Serial.printf("[BOOT] Installing: %s (%u bytes)\n", path.c_str(), (unsigned)size);
  if (!Update.begin(size)) {
    Serial.printf("[BOOT] Update.begin failed: %s\n", Update.errorString());
    screen("IMAGE TOO LARGE", C_RED, "NO OTA PARTITION?", C_WHITE);
    f.close();
    return;
  }

  progressScreen(name.c_str(), 0);
  uint8_t buffer[4096];
  uint32_t written = 0;
  int lastPct = -1;
  bool writeFailed = false;
  while (written < size) {
    const int read = f.read(buffer, sizeof(buffer));
    if (read <= 0) break;
    if (Update.write(buffer, (size_t)read) != (size_t)read) { writeFailed = true; break; }
    written += (uint32_t)read;
    const int pct = (int)((uint64_t)written * 100 / size);
    if (pct != lastPct) { progressScreen(name.c_str(), pct); lastPct = pct; }
    delay(0);
  }
  f.close();

  if (writeFailed || written != size) {
    Serial.printf("[BOOT] Incomplete write (%u/%u): %s\n", (unsigned)written, (unsigned)size, Update.errorString());
    Update.abort();
    screen("UPDATE FAILED", C_RED, "INSTALLER KEPT", C_WHITE);
    return;
  }
  if (!Update.end(true)) {
    Serial.printf("[BOOT] Verification failed: %s\n", Update.errorString());
    screen("VERIFY FAILED", C_RED, "INSTALLER KEPT", C_WHITE);
    return;
  }

  // Success: rename the applied image so it does not trigger again.
  SD.remove(path + ".bak");
  SD.rename(path, path + ".bak");
  Serial.println("[BOOT] Installation complete; rebooting into the firmware.");
  screen("COMPLETE", C_GREEN, "REBOOTING...", C_WHITE);
  delay(1500);
  ESP.restart();
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n[BOOT] SD firmware installer (bootstrap)");

  forceOutputsSafe();
  tftInit();
  screen("STARTING...", C_WHITE, nullptr, C_BLACK);

  if (!beginSD()) {
    Serial.println("[BOOT] SD init failed.");
    screen("INSERT SD CARD", C_YELLOW, "THEN RESET", C_GREY);
    return;
  }

  String name;
  if (!findImage(name)) {
    Serial.println("[BOOT] No fw_v*.bin found.");
    screen("COPY fw_v*.bin TO SD", C_YELLOW, "THEN RESET", C_GREY);
    return;
  }

  uint32_t size = 0;
  if (!imageValid("/" + name, size)) {
    screen("INVALID IMAGE", C_RED, name.c_str(), C_WHITE);
    return;
  }

  Serial.printf("[BOOT] Found: %s (%u bytes)\n", name.c_str(), (unsigned)size);
  for (int s = 3; s >= 1; --s) {
    char line[40];
    snprintf(line, sizeof(line), "INSTALLING IN %d...", s);
    screen(name.c_str(), C_GREEN, line, C_WHITE);
    delay(1000);
  }
  install(name, size);
  // Reaching here means nothing was installed; the error stays on screen and the installer remains.
}

void loop() {
  delay(1000);
}
