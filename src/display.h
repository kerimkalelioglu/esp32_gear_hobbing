#pragma once

#include <Arduino.h>
#include <SPI.h>
#include "StencilGfx.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace HW {

// Minimal ILI9341 transport: no Adafruit dependency and no full framebuffer.
// The feature-complete renderer paints one premultiplied ARGB32 tile, which is
// converted to RGB565 and sent in a single contiguous SPI transaction.
class ILI9341Display final {
 public:
  static constexpr int WIDTH = 320;
  static constexpr int HEIGHT = 240;
  static constexpr int TILE_HEIGHT = 16;

  ILI9341Display(SPIClass& spi, int chipSelect, int dataCommand, int reset) noexcept;

  bool begin(std::uint32_t frequencyHz = 40'000'000U) noexcept;
  void setBrightness(std::uint8_t percent) noexcept;
  [[nodiscard]] bool usesPsramFrameBuffer() const noexcept {
    return frameBuffer_ != nullptr;
  }
  // Last rendered frame (ARGB32, WIDTH x HEIGHT) or nullptr without PSRAM.
  [[nodiscard]] const std::uint32_t* frame() const noexcept { return frameBuffer_; }
  [[nodiscard]] std::uint32_t lastRasterMicros() const noexcept {
    return lastRasterMicros_;
  }
  [[nodiscard]] std::uint32_t lastTransferMicros() const noexcept {
    return lastTransferMicros_;
  }

  template <typename Painter>
  void render(Painter&& painter) noexcept {
    lastRasterMicros_ = 0;
    lastTransferMicros_ = 0;
    // WROVER fast path: rasterize the scene once into PSRAM, then stream one
    // uninterrupted address window. This avoids re-running the complete vector
    // painter for every 16-row tile and makes screen transitions much cleaner.
    if (frameBuffer_) {
      std::fill_n(frameBuffer_, WIDTH * HEIGHT, 0u);
      auto frame = stencil::gfx::Surface::wrap(WIDTH, HEIGHT, frameBuffer_);
      const std::uint32_t rasterStarted = micros();
      std::forward<Painter>(painter)(frame);
      lastRasterMicros_ = micros() - rasterStarted;
      const std::uint32_t transferStarted = micros();
      pushFrame();
      lastTransferMicros_ = micros() - transferStarted;
      return;
    }

    // No-PSRAM fallback keeps RAM use bounded. Guard rows preserve AA coverage
    // at tile boundaries while the reference painter clips to the tile surface.
    for (int top = 0; top < HEIGHT; top += TILE_HEIGHT) {
      const int rows = std::min(TILE_HEIGHT, HEIGHT - top);
      const int guardAbove = top > 0 ? 1 : 0;
      const int guardBelow = top + rows < HEIGHT ? 1 : 0;
      const int renderTop = top - guardAbove;
      const int renderRows = rows + guardAbove + guardBelow;
      std::fill_n(argbBuffer_, WIDTH * renderRows, 0u);
      auto tile = stencil::gfx::Surface::wrap(WIDTH, renderRows, argbBuffer_, 0,
                                              renderTop);
      const std::uint32_t rasterStarted = micros();
      std::forward<Painter>(painter)(tile);
      lastRasterMicros_ += micros() - rasterStarted;
      convertToRgb565(argbBuffer_ + guardAbove * WIDTH, rows);
      const std::uint32_t transferStarted = micros();
      pushTile(top, rows);
      lastTransferMicros_ += micros() - transferStarted;
    }
  }

 private:
  SPIClass& spi_;
  int chipSelect_;
  int dataCommand_;
  int reset_;
  std::uint32_t frequencyHz_{40'000'000U};
  std::uint32_t* frameBuffer_{nullptr};
  std::uint32_t lastRasterMicros_{0};
  std::uint32_t lastTransferMicros_{0};
  alignas(4) std::uint32_t argbBuffer_[WIDTH * (TILE_HEIGHT + 2)]{};
  alignas(4) std::uint16_t rgb565Buffer_[WIDTH * TILE_HEIGHT]{};

  void command(std::uint8_t value) noexcept;
  void data(std::uint8_t value) noexcept;
  void data(const std::uint8_t* bytes, std::size_t count) noexcept;
  void setAddressWindow(int x, int y, int width, int height) noexcept;
  void convertToRgb565(const std::uint32_t* source, int rows) noexcept;
  void pushFrame() noexcept;
  void pushTile(int top, int rows) noexcept;
};

}  // namespace HW
