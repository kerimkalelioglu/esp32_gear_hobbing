#include "display.h"

#include <esp32-hal-psram.h>

namespace HW {
namespace {

constexpr std::uint8_t kSoftwareReset = 0x01;
constexpr std::uint8_t kSleepOut = 0x11;
constexpr std::uint8_t kDisplayOn = 0x29;
constexpr std::uint8_t kColumnAddress = 0x2A;
constexpr std::uint8_t kPageAddress = 0x2B;
constexpr std::uint8_t kMemoryWrite = 0x2C;
constexpr std::uint8_t kMemoryAccess = 0x36;
constexpr std::uint8_t kPixelFormat = 0x3A;

}  // namespace

ILI9341Display::ILI9341Display(SPIClass& spi, int chipSelect, int dataCommand,
                               int reset) noexcept
    : spi_(spi), chipSelect_(chipSelect), dataCommand_(dataCommand), reset_(reset) {}

bool ILI9341Display::begin(std::uint32_t frequencyHz) noexcept {
  frequencyHz_ = frequencyHz;
  pinMode(chipSelect_, OUTPUT);
  pinMode(dataCommand_, OUTPUT);
  digitalWrite(chipSelect_, HIGH);
  digitalWrite(dataCommand_, HIGH);

  if (reset_ >= 0) {
    pinMode(reset_, OUTPUT);
    digitalWrite(reset_, HIGH);
    delay(5);
    digitalWrite(reset_, LOW);
    delay(20);
    digitalWrite(reset_, HIGH);
    delay(120);
  }

  spi_.beginTransaction(SPISettings(frequencyHz_, MSBFIRST, SPI_MODE0));
  command(kSoftwareReset);
  spi_.endTransaction();
  delay(150);

  spi_.beginTransaction(SPISettings(frequencyHz_, MSBFIRST, SPI_MODE0));
  command(0x28);  // display off
  command(0xEF); const std::uint8_t panelControl[] = {0x03, 0x80, 0x02}; data(panelControl, 3);
  command(0xCF); const std::uint8_t powerB[] = {0x00, 0xC1, 0x30}; data(powerB, 3);
  command(0xED); const std::uint8_t powerSeq[] = {0x64, 0x03, 0x12, 0x81}; data(powerSeq, 4);
  command(0xE8); const std::uint8_t driverTimingA[] = {0x85, 0x00, 0x78}; data(driverTimingA, 3);
  command(0xCB); const std::uint8_t powerA[] = {0x39, 0x2C, 0x00, 0x34, 0x02}; data(powerA, 5);
  command(0xF7); data(0x20);
  command(0xEA); const std::uint8_t driverTimingB[] = {0x00, 0x00}; data(driverTimingB, 2);
  command(0xC0); data(0x23);  // power control 1
  command(0xC1); data(0x10);  // power control 2
  command(0xC5); const std::uint8_t vcom1[] = {0x3E, 0x28}; data(vcom1, 2);
  command(0xC7); data(0x86);  // VCOM control 2
  // Matches Adafruit_ILI9341::setRotation(3): MX | MY | MV | BGR.
  command(kMemoryAccess); data(0xE8);
  command(0x37); data(0x00);           // vertical scroll start = 0
  command(kPixelFormat); data(0x55);   // 16-bit RGB565
  command(0xB1); const std::uint8_t frameRate[] = {0x00, 0x18}; data(frameRate, 2);
  command(0xB6); const std::uint8_t displayFunction[] = {0x08, 0x82, 0x27}; data(displayFunction, 3);
  command(0xF2); data(0x00);
  command(0x26); data(0x01);
  const std::uint8_t positiveGamma[] = {
      0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
      0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00};
  command(0xE0); data(positiveGamma, sizeof(positiveGamma));
  const std::uint8_t negativeGamma[] = {
      0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
      0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F};
  command(0xE1); data(negativeGamma, sizeof(negativeGamma));
  command(kSleepOut);
  spi_.endTransaction();
  delay(150);

  spi_.beginTransaction(SPISettings(frequencyHz_, MSBFIRST, SPI_MODE0));
  command(kDisplayOn);
  spi_.endTransaction();
  delay(150);

  // A full ARGB frame is deliberately PSRAM-only. Falling back to malloc on a
  // classic ESP32 would consume almost all internal RAM and starve motion/SD.
  if (!frameBuffer_ && psramFound()) {
    frameBuffer_ = static_cast<std::uint32_t*>(
        ps_malloc(static_cast<std::size_t>(WIDTH) * HEIGHT * sizeof(std::uint32_t)));
  }
  return true;
}

void ILI9341Display::setBrightness(std::uint8_t) noexcept {
  // The current PCB has no backlight PWM pin. Kept as an explicit no-op so a
  // board revision can add it without changing HMI code.
}

void ILI9341Display::command(std::uint8_t value) noexcept {
  digitalWrite(dataCommand_, LOW);
  digitalWrite(chipSelect_, LOW);
  spi_.transfer(value);
  digitalWrite(chipSelect_, HIGH);
}

void ILI9341Display::data(std::uint8_t value) noexcept {
  data(&value, 1);
}

void ILI9341Display::data(const std::uint8_t* bytes, std::size_t count) noexcept {
  if (!bytes || count == 0) return;
  digitalWrite(dataCommand_, HIGH);
  digitalWrite(chipSelect_, LOW);
  spi_.writeBytes(bytes, static_cast<std::uint32_t>(count));
  digitalWrite(chipSelect_, HIGH);
}

void ILI9341Display::setAddressWindow(int x, int y, int width, int height) noexcept {
  const std::uint16_t x1 = static_cast<std::uint16_t>(x);
  const std::uint16_t x2 = static_cast<std::uint16_t>(x + width - 1);
  const std::uint16_t y1 = static_cast<std::uint16_t>(y);
  const std::uint16_t y2 = static_cast<std::uint16_t>(y + height - 1);
  const std::uint8_t columns[] = {static_cast<std::uint8_t>(x1 >> 8),
                                  static_cast<std::uint8_t>(x1),
                                  static_cast<std::uint8_t>(x2 >> 8),
                                  static_cast<std::uint8_t>(x2)};
  const std::uint8_t pages[] = {static_cast<std::uint8_t>(y1 >> 8),
                                static_cast<std::uint8_t>(y1),
                                static_cast<std::uint8_t>(y2 >> 8),
                                static_cast<std::uint8_t>(y2)};
  command(kColumnAddress);
  data(columns, sizeof(columns));
  command(kPageAddress);
  data(pages, sizeof(pages));
  command(kMemoryWrite);
}

void ILI9341Display::convertToRgb565(const std::uint32_t* source,
                                     int rows) noexcept {
  if (!source || rows <= 0) return;
  const int count = WIDTH * rows;
  for (int index = 0; index < count; ++index) {
    const std::uint32_t argb = source[index];
    // HMI screens paint an opaque background. This fallback still handles a
    // partially transparent custom painter by compositing it over black.
    const std::uint32_t red = (argb >> 16) & 0xffu;
    const std::uint32_t green = (argb >> 8) & 0xffu;
    const std::uint32_t blue = argb & 0xffu;
    rgb565Buffer_[index] = static_cast<std::uint16_t>(
        (((red * 31u + 127u) / 255u) << 11) |
        (((green * 63u + 127u) / 255u) << 5) |
        ((blue * 31u + 127u) / 255u));
  }
}

void ILI9341Display::pushFrame() noexcept {
  spi_.beginTransaction(SPISettings(frequencyHz_, MSBFIRST, SPI_MODE0));
  setAddressWindow(0, 0, WIDTH, HEIGHT);
  digitalWrite(dataCommand_, HIGH);
  digitalWrite(chipSelect_, LOW);
  for (int top = 0; top < HEIGHT; top += TILE_HEIGHT) {
    const int rows = std::min(TILE_HEIGHT, HEIGHT - top);
    convertToRgb565(frameBuffer_ + top * WIDTH, rows);
    spi_.writePixels(rgb565Buffer_,
                     static_cast<std::uint32_t>(WIDTH * rows * sizeof(std::uint16_t)));
  }
  digitalWrite(chipSelect_, HIGH);
  spi_.endTransaction();
}

void ILI9341Display::pushTile(int top, int rows) noexcept {
  spi_.beginTransaction(SPISettings(frequencyHz_, MSBFIRST, SPI_MODE0));
  setAddressWindow(0, top, WIDTH, rows);
  digitalWrite(dataCommand_, HIGH);
  digitalWrite(chipSelect_, LOW);
  // ESP32 SPIClass::writePixels byte-swaps RGB565 and sends one contiguous block.
  // The buffer is 32-bit aligned, allowing the core to use its optimized path.
  spi_.writePixels(rgb565Buffer_,
                   static_cast<std::uint32_t>(WIDTH * rows * sizeof(std::uint16_t)));
  digitalWrite(chipSelect_, HIGH);
  spi_.endTransaction();
}

}  // namespace HW
