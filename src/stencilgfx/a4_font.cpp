#include "a4_font.hpp"

#include <algorithm>
#include <cmath>

namespace stencil::gfx {
namespace {

std::uint8_t assetByte(const std::uint8_t* address) noexcept {
#if defined(ARDUINO)
  return pgm_read_byte(address);
#else
  return *address;
#endif
}

std::uint32_t premultiply(Rgba color, std::uint8_t coverage) noexcept {
  const double alpha = std::clamp(color.alpha, 0.0, 1.0) * coverage / 15.0;
  const auto channel = [alpha](double value) {
    return static_cast<std::uint32_t>(std::lround(
        std::clamp(value, 0.0, 1.0) * alpha * 255.0));
  };
  const std::uint32_t a = static_cast<std::uint32_t>(std::lround(alpha * 255.0));
  return (a << 24) | (channel(color.red) << 16) | (channel(color.green) << 8) |
         channel(color.blue);
}

std::uint32_t sourceOver(std::uint32_t destination,
                         std::uint32_t source) noexcept {
  const std::uint32_t sourceAlpha = source >> 24;
  const std::uint32_t inverseAlpha = 255u - sourceAlpha;
  const auto over = [inverseAlpha](std::uint32_t destinationChannel,
                                   std::uint32_t sourceChannel) {
    return std::min<std::uint32_t>(
        255, sourceChannel +
                 (destinationChannel * inverseAlpha + 127u) / 255u);
  };
  return (over(destination >> 24, source >> 24) << 24) |
         (over((destination >> 16) & 0xffu, (source >> 16) & 0xffu) << 16) |
         (over((destination >> 8) & 0xffu, (source >> 8) & 0xffu) << 8) |
         over(destination & 0xffu, source & 0xffu);
}

bool contains(VectorRect rect, int x, int y) noexcept {
  return x >= static_cast<int>(std::floor(rect.x)) &&
         y >= static_cast<int>(std::floor(rect.y)) &&
         x < static_cast<int>(std::ceil(rect.x + rect.width)) &&
         y < static_cast<int>(std::ceil(rect.y + rect.height));
}

}  // namespace

const A4Glyph& A4Font::glyph(char character) const noexcept {
  unsigned codepoint = static_cast<unsigned char>(character);
  if (codepoint < firstCodepoint || codepoint > lastCodepoint) codepoint = '?';
  return glyphs[codepoint - firstCodepoint];
}

TextMetrics measureText(const A4Font& font, const char* text) noexcept {
  if (!text || !*text || !font.glyphs) return {};
  int lineWidth = 0;
  int maximumWidth = 0;
  int lines = 1;
  for (const char* current = text; *current; ++current) {
    if (*current == '\n') {
      maximumWidth = std::max(maximumWidth, lineWidth);
      lineWidth = 0;
      ++lines;
    } else {
      lineWidth += font.glyph(*current).advance;
    }
  }
  return {std::max(maximumWidth, lineWidth), lines * font.lineHeight};
}

void drawTextA4(Surface& surface, const A4Font& font, VectorPoint origin,
                const char* text, Rgba color, VectorRect clip) noexcept {
  if (!surface.valid() || !font.glyphs || !font.packedPixels || !text) return;
  const int originX = surface.originX();
  const int originY = surface.originY();
  int cursorX = static_cast<int>(std::lround(origin.x));
  int cursorY = static_cast<int>(std::lround(origin.y));
  const int lineStart = cursorX;

  for (const char* current = text; *current; ++current) {
    if (*current == '\n') {
      cursorX = lineStart;
      cursorY += font.lineHeight;
      continue;
    }
    const A4Glyph& glyph = font.glyph(*current);
    const int left = cursorX + glyph.bearingX;
    const int top = cursorY + font.ascent + glyph.bearingY;
    const std::size_t pixelCount = static_cast<std::size_t>(glyph.width) * glyph.height;
    for (std::size_t index = 0; index < pixelCount; ++index) {
      const int globalX = left + static_cast<int>(index % glyph.width);
      const int globalY = top + static_cast<int>(index / glyph.width);
      const int localX = globalX - originX;
      const int localY = globalY - originY;
      if (localX < 0 || localY < 0 || localX >= surface.width() ||
          localY >= surface.height() || !contains(clip, globalX, globalY)) {
        continue;
      }
      const std::uint8_t packed =
          assetByte(font.packedPixels + glyph.dataOffset + index / 2);
      const std::uint8_t coverage =
          (index & 1u) == 0 ? static_cast<std::uint8_t>(packed >> 4)
                            : static_cast<std::uint8_t>(packed & 0x0fu);
      if (coverage == 0) continue;
      std::uint32_t* destination = surface.pixels() + localY * (surface.strideBytes() / 4) + localX;
      *destination = sourceOver(*destination, premultiply(color, coverage));
    }
    cursorX += glyph.advance;
  }
}

}  // namespace stencil::gfx
