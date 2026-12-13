#pragma once

#include <cstddef>
#include <cstdint>

#include "vector_graphics.hpp"

#if defined(ARDUINO)
#include <pgmspace.h>
#define STENCIL_ASSET_STORAGE PROGMEM
#else
#define STENCIL_ASSET_STORAGE
#endif

namespace stencil::gfx {

struct A4Glyph {
  std::uint32_t dataOffset{0};
  std::uint8_t width{0};
  std::uint8_t height{0};
  std::int8_t bearingX{0};
  std::int8_t bearingY{0};
  std::uint8_t advance{0};
};

struct A4Font {
  std::uint8_t firstCodepoint{32};
  std::uint8_t lastCodepoint{126};
  std::uint8_t ascent{0};
  std::uint8_t lineHeight{0};
  const A4Glyph* glyphs{nullptr};
  const std::uint8_t* packedPixels{nullptr};

  [[nodiscard]] const A4Glyph& glyph(char character) const noexcept;
};

struct TextMetrics {
  int width{0};
  int height{0};
};

[[nodiscard]] TextMetrics measureText(const A4Font& font,
                                      const char* text) noexcept;

// Draws a pre-rasterized A4 string directly into a premultiplied ARGB32
// surface. Coordinates and clip are in global screen space; Surface origin is
// applied automatically for low-memory ESP32 tiles.
void drawTextA4(Surface& surface, const A4Font& font, VectorPoint origin,
                const char* text, Rgba color,
                VectorRect clip = {-32768, -32768, 65535, 65535}) noexcept;

}  // namespace stencil::gfx
