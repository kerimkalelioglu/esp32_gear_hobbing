#pragma once
// Screens. Every screen keeps the three soft keys on the right edge, aligned
// with the physical UP / OK / DOWN buttons; only their labels change.

#include <cstdint>

namespace Gui {

enum class Tone : std::uint8_t { Normal, Muted, Good, Warn, Bad, Accent };

struct Row {
  const char* label = nullptr;
  const char* value = nullptr;
  Tone tone = Tone::Normal;  // colour of the value (label too for Bad/Warn rows)
};

struct Keys {
  const char* up = "UP";
  const char* ok = "OK";
  const char* down = "DOWN";
  bool okPrimary = true;
  bool okDanger = false;
};

struct ListView {
  const char* title = "";
  const char* subtitle = "";
  const char* badge = nullptr;
  Tone badgeTone = Tone::Muted;
  const Row* rows = nullptr;
  int count = 0;
  int selected = 0;
  int top = 0;
  bool editing = false;  // highlights the selected value
  Keys keys;
};

constexpr int kVisibleRows = 6;

void list(const ListView& view);

// Up to three lines in `detail`, separated by '\n'.
void message(const char* title, const char* detail, Tone tone, const Keys& keys);

void nameEditor(const char* title, const char* name, int cursor);

struct RunView {
  const char* title = "";
  const char* phase = "";
  const char* step = "";  // e.g. "PASS 3/10  START 1/2"
  float progress = 0;     // whole job, 0..1
  double x = 0, z = 0, b = 0, c = 0;  // mm, mm, rev, rev
  std::uint32_t elapsedS = 0;
  std::int32_t remainingS = -1;  // -1: unknown
  const char* rate = "";         // e.g. "B 200 RPM"
  bool stopping = false;
};

void run(const RunView& view);

void progress(const char* title, const char* detail, std::uint32_t done,
              std::uint32_t total);

}  // namespace Gui
