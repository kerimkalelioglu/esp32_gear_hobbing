#include "gui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "StencilGfx.h"
#include "board.h"
#include "model.h"

namespace Gui {
namespace {

using stencil::gfx::A4Font;
using stencil::gfx::DrawingContext;
using stencil::gfx::LineCap;
using stencil::gfx::LineJoin;
using stencil::gfx::Rgba;
using stencil::gfx::Surface;
using stencil::gfx::VectorPoint;
using stencil::gfx::VectorRect;
using stencil::gfx::assets::kInterBody12;
using stencil::gfx::assets::kInterCaption10;
using stencil::gfx::assets::kInterLabel11;
using stencil::gfx::assets::kInterTitle16;

constexpr int kW = 320;
constexpr int kH = 240;
constexpr int kHeader = 36;
constexpr double kRailX = 293.0;                   // soft key centre
constexpr double kKeyY[] = {41.0, 120.0, 199.0};   // UP, OK, DOWN
constexpr double kContentW = 258.0;                // left of the key rail
constexpr VectorRect kScreen{0, 0, kW, kH};

// Stable ILI9341 primaries (cheap panels render subtle shades badly).
const Rgba cBlack = Rgba::fromBytes(0, 0, 0);
const Rgba cNavy = Rgba::fromBytes(0, 0, 123);
const Rgba cGrey = Rgba::fromBytes(123, 125, 123);
const Rgba cLight = Rgba::fromBytes(198, 195, 198);
const Rgba cWhite = Rgba::fromBytes(255, 255, 255);
const Rgba cGreen = Rgba::fromBytes(0, 255, 0);
const Rgba cDarkGreen = Rgba::fromBytes(0, 125, 0);
const Rgba cYellow = Rgba::fromBytes(255, 255, 0);
const Rgba cRed = Rgba::fromBytes(255, 0, 0);
const Rgba cCyan = Rgba::fromBytes(0, 255, 255);

Rgba alpha(Rgba color, double value) {
  color.alpha = std::clamp(value, 0.0, 1.0);
  return color;
}

Rgba toneColor(Tone tone) {
  switch (tone) {
    case Tone::Muted: return cLight;
    case Tone::Good: return cGreen;
    case Tone::Warn: return cYellow;
    case Tone::Bad: return cRed;
    case Tone::Accent: return cCyan;
    default: return cWhite;
  }
}

void fill(DrawingContext& g, VectorRect r, double radius, Rgba color) {
  g.setSource(color);
  if (radius > 0) g.roundedRectangle(r, radius, radius);
  else g.rectangle(r);
  g.fill();
}

void stroke(DrawingContext& g, VectorRect r, double radius, Rgba color, double w = 1.0) {
  g.setSource(color);
  g.setLineWidth(w);
  g.setLineJoin(LineJoin::Round);
  if (radius > 0) g.roundedRectangle(r, radius, radius);
  else g.rectangle(r);
  g.stroke();
}

void line(DrawingContext& g, VectorPoint a, VectorPoint b, Rgba color, double w = 1.0) {
  g.setSource(color);
  g.setLineWidth(w);
  g.setLineCap(LineCap::Round);
  g.moveTo(a.x, a.y);
  g.lineTo(b.x, b.y);
  g.stroke();
}

int textWidth(const A4Font& font, const char* s) {
  return s ? stencil::gfx::measureText(font, s).width : 0;
}

void text(Surface& s, const A4Font& font, double x, double y, const char* value,
          Rgba color) {
  stencil::gfx::drawTextA4(s, font, {x, y}, value ? value : "", color, kScreen);
}

// Draws text, shortening it with "..." when it does not fit maxWidth.
void fitted(Surface& s, const A4Font& font, double x, double y, int maxWidth,
            const char* value, Rgba color) {
  if (!value || maxWidth <= 0) return;
  if (textWidth(font, value) <= maxWidth) {
    text(s, font, x, y, value, color);
    return;
  }
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%s", value);
  std::size_t n = std::strlen(buffer);
  while (n > 3 && textWidth(font, buffer) > maxWidth) buffer[--n] = '\0';
  if (n >= 3) std::memcpy(buffer + n - 3, "...", 3);
  text(s, font, x, y, buffer, color);
}

void background(DrawingContext& g) { fill(g, kScreen, 0, cBlack); }

void appBar(Surface& s, DrawingContext& g, const char* title, const char* subtitle,
            const char* badge, Tone badgeTone) {
  line(g, {0, kHeader - 0.5}, {kW, kHeader - 0.5}, alpha(cGrey, 0.7));
  const bool sub = subtitle && *subtitle;
  fitted(s, kInterBody12, 10, sub ? 3 : 10, 170, title, cWhite);
  if (sub) fitted(s, kInterCaption10, 10, 20, 170, subtitle, cLight);
  if (badge && *badge) {
    const Rgba color = toneColor(badgeTone);
    const int w = std::clamp(textWidth(kInterCaption10, badge) + 24, 50, 92);
    const double left = 266.0 - w;
    fill(g, {left, 8, (double)w, 20}, 10, cNavy);
    g.setSource(color);
    g.circle({left + 10, 18}, 3.0);
    g.fill();
    fitted(s, kInterCaption10, left + 17, 13, w - 21, badge, color);
  }
}

void softKeys(Surface& s, DrawingContext& g, const Keys& keys) {
  const char* labels[3] = {keys.up, keys.ok, keys.down};
  for (int i = 0; i < 3; ++i) {
    const char* label = labels[i];
    if (!label || !*label) continue;
    constexpr double w = 46, h = 58;
    const VectorRect r{kRailX - w / 2, kKeyY[i] - h / 2, w, h};
    Rgba bg = cNavy, fg = cWhite;
    if (i == 1 && keys.okDanger) {
      bg = cRed;
    } else if (i == 1 && keys.okPrimary) {
      bg = cGreen;
      fg = cBlack;
    }
    fill(g, r, 12, bg);
    stroke(g, r, 12, alpha(cGrey, 0.8), 0.8);
    const int tw = textWidth(kInterCaption10, label);
    fitted(s, kInterCaption10, kRailX - std::min<double>(tw, w - 6) / 2, kKeyY[i] - 6,
           (int)w - 6, label, fg);
  }
}

template <typename Painter>
void render(Painter&& painter) {
  Board::display().render([&](Surface& surface) {
    DrawingContext g(surface);
    painter(surface, g);
  });
}

}  // namespace

void list(const ListView& v) {
  render([&](Surface& s, DrawingContext& g) {
    background(g);
    appBar(s, g, v.title, v.subtitle, v.badge, v.badgeTone);
    constexpr double rowH = 32.0, top = 40.0;
    for (int r = 0; r < kVisibleRows; ++r) {
      const int index = v.top + r;
      if (index < 0 || index >= v.count) break;
      const Row& row = v.rows[index];
      const bool sel = index == v.selected;
      const double y = top + r * rowH;
      fill(g, {6, y, kContentW, rowH - 4}, 7, sel ? (v.editing ? cDarkGreen : cNavy) : cBlack);
      if (sel) fill(g, {6, y + 5, 3, rowH - 14}, 1.5, v.editing ? cYellow : cGreen);
      const Rgba labelColor = (row.tone == Tone::Bad || row.tone == Tone::Warn)
                                  ? toneColor(row.tone)
                                  : cWhite;
      const int valueW = row.value ? textWidth(kInterLabel11, row.value) : 0;
      const int labelMax = row.value ? (int)kContentW - 24 - std::min(valueW, 130) : (int)kContentW - 20;
      fitted(s, kInterBody12, 15, y + 7, labelMax, row.label, labelColor);
      if (row.value) {
        const Rgba vc = sel && v.editing ? cYellow : toneColor(row.tone);
        const int w = std::min(valueW, 130);
        fitted(s, kInterLabel11, 6 + kContentW - 8 - w, y + 8, 130, row.value, vc);
      }
    }
    // Scroll indicator when the list is longer than the screen.
    if (v.count > kVisibleRows) {
      const double trackTop = 42, trackH = kVisibleRows * rowH - 8;
      const double thumbH = std::max(14.0, trackH * kVisibleRows / v.count);
      const double thumbY =
          trackTop + (trackH - thumbH) * v.top / std::max(1, v.count - kVisibleRows);
      fill(g, {266, trackTop, 2, trackH}, 1, alpha(cGrey, 0.6));
      fill(g, {265, thumbY, 4, thumbH}, 2, cLight);
    }
    softKeys(s, g, v.keys);
  });
}

void message(const char* title, const char* detail, Tone tone, const Keys& keys) {
  render([&](Surface& s, DrawingContext& g) {
    background(g);
    const Rgba accent = toneColor(tone);
    fill(g, {8, 24, kContentW, 190}, 16, cNavy);
    fill(g, {8, 24, 6, 190}, 3, accent);
    fitted(s, kInterTitle16, 26, 44, (int)kContentW - 30, title, accent);
    char buffer[160];
    std::snprintf(buffer, sizeof(buffer), "%s", detail ? detail : "");
    double y = 92;
    char* save = nullptr;
    for (char* part = strtok_r(buffer, "\n", &save); part && y < 200;
         part = strtok_r(nullptr, "\n", &save)) {
      fitted(s, kInterBody12, 26, y, (int)kContentW - 30, part, cWhite);
      y += 26;
    }
    softKeys(s, g, keys);
  });
}

void nameEditor(const char* title, const char* name, int cursor) {
  render([&](Surface& s, DrawingContext& g) {
    background(g);
    appBar(s, g, title, "HOLD OK TO FINISH", "NAME", Tone::Accent);
    constexpr double cellW = 20, cellH = 34, left = 12, y = 80;
    for (int i = 0; i < Hob::kNameLen; ++i) {
      const double x = left + i * cellW;
      const bool sel = i == cursor;
      fill(g, {x, y, cellW - 2, cellH}, 4, sel ? cDarkGreen : cNavy);
      char ch[2] = {name[i] ? name[i] : ' ', 0};
      if (ch[0] == ' ' && sel) ch[0] = '_';
      const int w = textWidth(kInterTitle16, ch);
      text(s, kInterTitle16, x + (cellW - 2 - w) / 2, y + 8, ch, sel ? cYellow : cWhite);
    }
    fitted(s, kInterCaption10, 12, 140, 240, "UP/DOWN: CHANGE LETTER", cLight);
    fitted(s, kInterCaption10, 12, 158, 240, "OK: NEXT LETTER", cLight);
    fitted(s, kInterCaption10, 12, 176, 240, "HOLD OK: DONE", cLight);
    Keys keys;
    keys.up = "+";
    keys.ok = "NEXT";
    keys.down = "-";
    softKeys(s, g, keys);
  });
}

void run(const RunView& v) {
  render([&](Surface& s, DrawingContext& g) {
    background(g);
    appBar(s, g, v.title, v.phase, v.stopping ? "STOPPING" : "RUNNING",
           v.stopping ? Tone::Warn : Tone::Good);
    // Progress bar
    const float p = std::clamp(v.progress, 0.0f, 1.0f);
    fill(g, {8, 46, kContentW, 14}, 7, cNavy);
    if (p > 0) fill(g, {8, 46, kContentW * p, 14}, 7, v.stopping ? cYellow : cGreen);
    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), "%d%%", (int)(p * 100.0f + 0.5f));
    text(s, kInterCaption10, 12, 64, buffer, cLight);
    fitted(s, kInterCaption10, 60, 64, 200, v.step, cWhite);

    // Axis read-out
    const char* names[4] = {"X", "Z", "B", "C"};
    const double values[4] = {v.x, v.z, v.b, v.c};
    const char* units[4] = {"mm", "mm", "rev", "rev"};
    for (int i = 0; i < 4; ++i) {
      const double y = 86 + i * 26;
      fill(g, {8, y, kContentW, 22}, 6, alpha(cNavy, 0.6));
      text(s, kInterBody12, 16, y + 4, names[i], cCyan);
      std::snprintf(buffer, sizeof(buffer), "%.3f %s", values[i], units[i]);
      const int w = textWidth(kInterBody12, buffer);
      text(s, kInterBody12, 8 + kContentW - 10 - w, y + 4, buffer, cWhite);
    }
    std::snprintf(buffer, sizeof(buffer), "TIME %lu:%02lu", (unsigned long)(v.elapsedS / 60),
                  (unsigned long)(v.elapsedS % 60));
    text(s, kInterLabel11, 12, 196, buffer, cLight);
    if (v.remainingS >= 0) {
      std::snprintf(buffer, sizeof(buffer), "LEFT ~%ld:%02ld", (long)(v.remainingS / 60),
                    (long)(v.remainingS % 60));
      text(s, kInterLabel11, 130, 196, buffer, cLight);
    }
    fitted(s, kInterLabel11, 12, 216, 240, v.rate, cLight);
    Keys keys;
    keys.up = nullptr;
    keys.down = nullptr;
    keys.ok = "STOP";
    keys.okDanger = true;
    softKeys(s, g, keys);
  });
}

void progress(const char* title, const char* detail, std::uint32_t done,
              std::uint32_t total) {
  render([&](Surface& s, DrawingContext& g) {
    background(g);
    appBar(s, g, title, detail, nullptr, Tone::Muted);
    const double p = total ? std::min(1.0, (double)done / total) : 0.0;
    fill(g, {12, 110, 296, 16}, 8, cNavy);
    if (p > 0) fill(g, {12, 110, 296 * p, 16}, 8, cGreen);
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%d%%", (int)(p * 100 + 0.5));
    text(s, kInterTitle16, 140, 140, buffer, cWhite);
  });
}

}  // namespace Gui
