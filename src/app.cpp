#include "app.h"

#include <Arduino.h>
#include <SD.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
#include <string>
#include <vector>

#include "board.h"
#include "buttons.h"
#include "calc.h"
#include "gui.h"
#include "motion.h"
#include "runner.h"
#include "storage.h"
#include "version.h"

namespace App {
namespace {

using namespace Hob;
using Gui::Tone;
using Buttons::Event;

// ---------------------------------------------------------------- helpers

std::string fmt(const char* format, ...) {
  char buffer[64];
  va_list args;
  va_start(args, format);
  std::vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  return buffer;
}

struct Item {
  std::string label;
  std::string value;
  Tone tone = Tone::Normal;
};

Event waitEvent() {
  while (true) {
    const Event e = Buttons::poll();
    if (e != Event::None) return e;
    delay(5);
  }
}

int clampTop(int selected, int top, int count) {
  if (selected < top) top = selected;
  if (selected >= top + Gui::kVisibleRows) top = selected - Gui::kVisibleRows + 1;
  return std::max(0, std::min(top, std::max(0, count - Gui::kVisibleRows)));
}

void drawItems(const char* title, const char* subtitle, const std::vector<Item>& items,
               int selected, int top, bool editing, const char* badge, Tone badgeTone,
               const Gui::Keys& keys) {
  std::vector<Gui::Row> rows(items.size());
  for (std::size_t i = 0; i < items.size(); ++i) {
    rows[i].label = items[i].label.c_str();
    rows[i].value = items[i].value.empty() ? nullptr : items[i].value.c_str();
    rows[i].tone = items[i].tone;
  }
  Gui::ListView v;
  v.title = title;
  v.subtitle = subtitle;
  v.badge = badge;
  v.badgeTone = badgeTone;
  v.rows = rows.data();
  v.count = (int)rows.size();
  v.selected = selected;
  v.top = top;
  v.editing = editing;
  v.keys = keys;
  Gui::list(v);
}

Gui::Keys selectKeys(const char* ok = "SELECT") {
  Gui::Keys k;
  k.ok = ok;
  return k;
}

// Scrolling list; returns the chosen index.
int choose(const char* title, const char* subtitle, const std::vector<Item>& items,
           int selected = 0, const char* badge = nullptr, Tone badgeTone = Tone::Muted) {
  const int n = (int)items.size();
  selected = std::max(0, std::min(selected, n - 1));
  int top = clampTop(selected, 0, n);
  bool dirty = true;
  while (true) {
    if (dirty) {
      drawItems(title, subtitle, items, selected, top, false, badge, badgeTone, selectKeys());
      dirty = false;
    }
    switch (waitEvent()) {
      case Event::Up: selected = (selected + n - 1) % n; dirty = true; break;
      case Event::Down: selected = (selected + 1) % n; dirty = true; break;
      case Event::OkShort:
      case Event::OkLong: return selected;
      default: break;
    }
    top = clampTop(selected, top, n);
  }
}

bool confirm(const char* title, const char* yes, const char* no = "CANCEL") {
  return choose(title, "", {{no}, {yes, "", Tone::Warn}}) == 1;
}

void notice(const char* title, const char* detail, Tone tone) {
  Gui::Keys k;
  k.up = nullptr;
  k.down = nullptr;
  k.ok = "OK";
  Gui::message(title, detail, tone, k);
  Buttons::waitRelease();
  while (true) {
    const Event e = waitEvent();
    if (e == Event::OkShort || e == Event::OkLong) return;
  }
}

std::string minutesText(double minutes) {
  const long total = (long)std::lround(minutes * 60.0);
  if (total >= 3600) return fmt("%ld H %02ld MIN", total / 3600, (total / 60) % 60);
  return fmt("%ld MIN %02ld S", total / 60, total % 60);
}

const char* kHandNames[] = {"RH", "LH"};
const char* kRotNames[] = {"CW", "CCW"};
const char* kToolTypeNames[] = {"HOB", "THREAD"};
const char* kJobTypeNames[] = {"GEAR", "WORM"};
const char* kNoYes[] = {"NO", "YES"};

// ---------------------------------------------------------------- name editor

const char kCharset[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-./";

void editName(const char* title, char* name) {
  char work[kNameLen + 1];
  std::memset(work, ' ', kNameLen);
  work[kNameLen] = '\0';
  std::memcpy(work, name, std::min<std::size_t>(std::strlen(name), kNameLen));
  int cursor = 0;
  Buttons::waitRelease();
  bool dirty = true;
  while (true) {
    if (dirty) {
      Gui::nameEditor(title, work, cursor);
      dirty = false;
    }
    const Event e = waitEvent();
    const char* at = std::strchr(kCharset, work[cursor]);
    int index = at ? (int)(at - kCharset) : 0;
    const int n = (int)std::strlen(kCharset);
    if (e == Event::Up) work[cursor] = kCharset[(index + 1) % n];
    else if (e == Event::Down) work[cursor] = kCharset[(index + n - 1) % n];
    else if (e == Event::OkShort) cursor = (cursor + 1) % kNameLen;
    else if (e == Event::OkLong) break;
    dirty = true;
  }
  int end = kNameLen;
  while (end > 0 && work[end - 1] == ' ') --end;
  work[end] = '\0';
  std::strcpy(name, end ? work : "NONAME");
  Buttons::waitRelease();
}

// ---------------------------------------------------------------- field editor

struct Field {
  enum Kind : std::uint8_t { Float, Int, Choice, Name, Action };
  const char* label;
  Kind kind;
  void* ptr = nullptr;
  double min = 0, max = 0, step = 1;
  int decimals = 0;
  const char* const* options = nullptr;
  int optionCount = 0;
  const char* unit = "";
};

Field fFloat(const char* label, float* p, double lo, double hi, double step, int dec,
             const char* unit = "") {
  Field f{label, Field::Float, p};
  f.min = lo;
  f.max = hi;
  f.step = step;
  f.decimals = dec;
  f.unit = unit;
  return f;
}

Field fInt(const char* label, std::int32_t* p, int lo, int hi, int step,
           const char* unit = "") {
  Field f{label, Field::Int, p};
  f.min = lo;
  f.max = hi;
  f.step = step;
  f.unit = unit;
  return f;
}

template <typename E>
Field fChoice(const char* label, E* p, const char* const* options, int count) {
  static_assert(sizeof(E) == 1, "choice fields are stored in one byte");
  Field f{label, Field::Choice, p};
  f.options = options;
  f.optionCount = count;
  return f;
}

Field fName(char* name) { return Field{"NAME", Field::Name, name}; }
Field fAction(const char* label) { return Field{label, Field::Action}; }

std::string fieldValue(const Field& f) {
  switch (f.kind) {
    case Field::Float:
      return fmt("%.*f %s", f.decimals, (double)*(float*)f.ptr, f.unit);
    case Field::Int:
      return fmt("%ld %s", (long)*(std::int32_t*)f.ptr, f.unit);
    case Field::Choice: {
      const int v = *(std::uint8_t*)f.ptr;
      return v < f.optionCount ? f.options[v] : "?";
    }
    case Field::Name: return (const char*)f.ptr;
    default: return "";
  }
}

void adjust(Field& f, int direction) {
  const std::uint32_t held = Buttons::repeatHeldMs();
  const double mult = held > 4000 ? 100 : held > 1500 ? 10 : 1;
  if (f.kind == Field::Float) {
    float& v = *(float*)f.ptr;
    double n = v + direction * f.step * mult;
    n = std::round(n / f.step) * f.step;
    v = (float)std::max(f.min, std::min(f.max, n));
  } else if (f.kind == Field::Int) {
    std::int32_t& v = *(std::int32_t*)f.ptr;
    const double n = v + direction * f.step * mult;
    v = (std::int32_t)std::max(f.min, std::min(f.max, n));
  }
}

enum class EditResult : std::uint8_t { Save, Cancel, Action };

// Edits fields built by `build` (rebuilt after every change, so a type switch
// changes the visible fields). Ends with SAVE / CANCEL rows. An Action field
// returns EditResult::Action with its label in `action`.
template <typename Build>
EditResult editFields(const char* title, const char* subtitle, Build build,
                      const char** action = nullptr) {
  int selected = 0, top = 0;
  bool editing = false;
  bool dirty = true;
  Buttons::waitRelease();
  while (true) {
    std::vector<Field> fields = build();
    std::vector<Item> items;
    for (const Field& f : fields) {
      Item it{f.label, fieldValue(f)};
      if (f.kind == Field::Action) it.tone = Tone::Warn;
      items.push_back(it);
    }
    items.push_back({"SAVE", "", Tone::Good});
    items.push_back({"CANCEL", "", Tone::Muted});
    const int n = (int)items.size();
    selected = std::min(selected, n - 1);
    top = clampTop(selected, top, n);
    if (dirty) {
      Gui::Keys keys = selectKeys(editing ? "DONE" : "SELECT");
      if (editing) {
        keys.up = "+";
        keys.down = "-";
      }
      drawItems(title, subtitle, items, selected, top, editing, editing ? "EDIT" : nullptr,
                Tone::Warn, keys);
      dirty = false;
    }
    const Event e = waitEvent();
    dirty = true;
    if (editing) {
      Field& f = fields[selected];
      if (e == Event::Up) adjust(f, +1);
      else if (e == Event::Down) adjust(f, -1);
      else if (e == Event::OkShort || e == Event::OkLong) editing = false;
      continue;
    }
    if (e == Event::Up) selected = (selected + n - 1) % n;
    else if (e == Event::Down) selected = (selected + 1) % n;
    else if (e == Event::OkShort || e == Event::OkLong) {
      if (selected == n - 2) return EditResult::Save;
      if (selected == n - 1) return EditResult::Cancel;
      Field& f = fields[selected];
      switch (f.kind) {
        case Field::Float:
        case Field::Int: editing = true; break;
        case Field::Choice: {
          std::uint8_t& v = *(std::uint8_t*)f.ptr;
          v = (std::uint8_t)((v + 1) % f.optionCount);
          break;
        }
        case Field::Name: editName(title, (char*)f.ptr); break;
        case Field::Action:
          if (action) *action = f.label;
          return EditResult::Action;
      }
    }
  }
}

// ---------------------------------------------------------------- tools

std::vector<Field> toolFields(Tool& t) {
  std::vector<Field> f;
  f.push_back(fName(t.name));
  f.push_back(fChoice("TYPE", &t.type, kToolTypeNames, 2));
  if (t.type == ToolType::Hob) {
    f.push_back(fFloat("MODULE", &t.module, 0.10, 2.00, 0.05, 2));
    f.push_back(fFloat("OUTER DIA", &t.outerDia, 10.0, 50.0, 0.05, 2, "MM"));
    f.push_back(fFloat("LEAD ANGLE", &t.leadAngle, 0.0, 30.0, 0.1, 1, "DEG"));
    f.push_back(fInt("STARTS", &t.starts, 1, 10, 1));
    f.push_back(fChoice("HAND", &t.hand, kHandNames, 2));
    f.push_back(fInt("B SPEED", &t.bRpm, 100, 500, 10, "RPM"));
    f.push_back(fChoice("B DIRECTION", &t.bDir, kRotNames, 2));
    f.push_back(fFloat("X OFFSET", &t.xOffset, -20.0, 20.0, 0.01, 2, "MM"));
  } else {
    f.push_back(fFloat("X OFFSET (TIP)", &t.xOffset, 0.0, 40.0, 0.01, 2, "MM"));
    f.push_back(fChoice("C DIRECTION", &t.cDir, kRotNames, 2));
  }
  return f;
}

void editTool(int slot) {
  Tool work = Storage::tool(slot);
  const std::string title = fmt("TOOL %02d", slot + 1);
  const EditResult r = editFields(title.c_str(), "CUTTER PARAMETERS",
                                  [&]() { return toolFields(work); });
  if (r == EditResult::Save) {
    work.used = 1;
    Storage::tool(slot) = work;
    Storage::saveTool(slot);
  }
}

std::string slotLabel(int slot, const char* name, bool used) {
  return fmt("%02d  %s", slot + 1, used ? name : "-");
}

void toolsMenu() {
  int selected = 0;
  while (true) {
    std::vector<Item> items{{"< BACK"}};
    for (int i = 0; i < kToolSlots; ++i) {
      const Tool& t = Storage::tool(i);
      items.push_back({slotLabel(i, t.name, t.used),
                       t.used ? kToolTypeNames[(int)t.type] : "EMPTY",
                       t.used ? Tone::Accent : Tone::Muted});
    }
    selected = choose("TOOLS", "CUTTER LIBRARY", items, selected);
    if (selected == 0) return;
    const int slot = selected - 1;
    if (!Storage::tool(slot).used) {
      const int type = choose("NEW TOOL", "SELECT TYPE", {{"HOB"}, {"THREAD"}, {"CANCEL"}});
      if (type == 2) continue;
      Tool t;
      t.type = (ToolType)type;
      std::snprintf(t.name, sizeof(t.name), "%s %02d", type ? "THREAD" : "HOB", slot + 1);
      Storage::tool(slot) = t;  // not marked used until saved
      editTool(slot);
      if (!Storage::tool(slot).used) Storage::tool(slot) = Tool{};
      continue;
    }
    const int action = choose(Storage::tool(slot).name, "TOOL",
                              {{"EDIT"}, {"DUPLICATE"}, {"DELETE", "", Tone::Bad}, {"BACK"}});
    if (action == 0) {
      editTool(slot);
    } else if (action == 1) {
      const int free = Storage::firstFreeTool();
      if (free < 0) {
        notice("LIBRARY FULL", "DELETE A TOOL FIRST", Tone::Warn);
      } else {
        Storage::tool(free) = Storage::tool(slot);
        Storage::saveTool(free);
        notice("DUPLICATED", fmt("COPIED TO SLOT %02d", free + 1).c_str(), Tone::Good);
      }
    } else if (action == 2 && confirm("DELETE TOOL?", "YES, DELETE")) {
      Storage::deleteTool(slot);
    }
  }
}

// ---------------------------------------------------------------- jobs

std::vector<Field> jobFields(Job& j) {
  std::vector<Field> f;
  f.push_back(fName(j.name));
  f.push_back(fChoice("TYPE", &j.type, kJobTypeNames, 2));
  if (j.type == JobType::Gear) {
    f.push_back(fFloat("MODULE", &j.module, 0.10, 2.00, 0.05, 2));
    f.push_back(fInt("TEETH", &j.teeth, 6, 200, 1));
    f.push_back(fFloat("HELIX", &j.helix, 0.0, 30.0, 0.5, 1, "DEG"));
    f.push_back(fChoice("HAND", &j.hand, kHandNames, 2));
    f.push_back(fFloat("FACE WIDTH", &j.faceWidth, 1.0, 50.0, 0.1, 1, "MM"));
    f.push_back(fFloat("Z FEED", &j.zFeed, 0.01, 1.00, 0.01, 2, "MM/REV"));
  } else {
    f.push_back(fFloat("MODULE (AXIAL)", &j.module, 0.10, 2.00, 0.05, 2));
    f.push_back(fInt("STARTS", &j.starts, 1, 6, 1));
    f.push_back(fFloat("PITCH DIA", &j.pitchDia, 3.0, 60.0, 0.05, 2, "MM"));
    f.push_back(fFloat("LENGTH", &j.length, 1.0, 50.0, 0.1, 1, "MM"));
    f.push_back(fChoice("HAND", &j.hand, kHandNames, 2));
    f.push_back(fInt("PASSES", &j.passes, 1, 50, 1));
    f.push_back(fInt("C SPEED", &j.cRpm, 1, Storage::settings().threadMaxRpm, 1, "RPM"));
  }
  f.push_back(fFloat("Z REF", &j.zRef, -55.0, 0.0, 0.01, 2, "MM"));
  return f;
}

void editJob(int slot) {
  Job work = Storage::job(slot);
  const std::string title = fmt("JOB %02d", slot + 1);
  const EditResult r =
      editFields(title.c_str(), "WORK PARAMETERS", [&]() { return jobFields(work); });
  if (r == EditResult::Save) {
    work.used = 1;
    Storage::job(slot) = work;
    Storage::saveJob(slot);
  }
}

void jobsMenu() {
  int selected = 0;
  while (true) {
    std::vector<Item> items{{"< BACK"}};
    for (int i = 0; i < kJobSlots; ++i) {
      const Job& j = Storage::job(i);
      items.push_back({slotLabel(i, j.name, j.used), j.used ? kJobTypeNames[(int)j.type] : "EMPTY",
                       j.used ? Tone::Accent : Tone::Muted});
    }
    selected = choose("JOBS", "WORK LIBRARY", items, selected);
    if (selected == 0) return;
    const int slot = selected - 1;
    if (!Storage::job(slot).used) {
      const int type = choose("NEW JOB", "SELECT TYPE", {{"GEAR"}, {"WORM"}, {"CANCEL"}});
      if (type == 2) continue;
      Job j;
      j.type = (JobType)type;
      std::snprintf(j.name, sizeof(j.name), "%s %02d", type ? "WORM" : "GEAR", slot + 1);
      Storage::job(slot) = j;
      editJob(slot);
      if (!Storage::job(slot).used) Storage::job(slot) = Job{};
      continue;
    }
    const int action = choose(Storage::job(slot).name, "JOB",
                              {{"EDIT"}, {"DUPLICATE"}, {"DELETE", "", Tone::Bad}, {"BACK"}});
    if (action == 0) {
      editJob(slot);
    } else if (action == 1) {
      const int free = Storage::firstFreeJob();
      if (free < 0) {
        notice("LIBRARY FULL", "DELETE A JOB FIRST", Tone::Warn);
      } else {
        Storage::job(free) = Storage::job(slot);
        Storage::saveJob(free);
        notice("DUPLICATED", fmt("COPIED TO SLOT %02d", free + 1).c_str(), Tone::Good);
      }
    } else if (action == 2 && confirm("DELETE JOB?", "YES, DELETE")) {
      Storage::deleteJob(slot);
    }
  }
}

// ---------------------------------------------------------------- run job

// Lists the used slots; returns the slot or -1 for BACK.
template <typename Get>
int pickSlot(const char* title, const char* subtitle, int count, Get get, int preferred) {
  std::vector<Item> items{{"< BACK"}};
  std::vector<int> slots{-1};
  int initial = 0;
  for (int i = 0; i < count; ++i) {
    const char* name = nullptr;
    const char* type = nullptr;
    if (!get(i, name, type)) continue;
    if (i == preferred) initial = (int)items.size();
    items.push_back({slotLabel(i, name, true), type, Tone::Accent});
    slots.push_back(i);
  }
  if (items.size() == 1) {
    notice(title, "LIBRARY IS EMPTY", Tone::Warn);
    return -1;
  }
  return slots[choose(title, subtitle, items, initial)];
}

std::vector<Item> summaryItems(const Tool& t, const Job& j, const Plan& p) {
  std::vector<Item> it;
  it.push_back({"TOOL", t.name, Tone::Accent});
  it.push_back({"JOB", j.name, Tone::Accent});
  for (int i = 0; i < p.noteCount; ++i) {
    const Note& n = p.notes[i];
    it.push_back({n.text, "", n.sev == Sev::Error ? Tone::Bad
                              : n.sev == Sev::Warn ? Tone::Warn
                                                   : Tone::Muted});
  }
  it.push_back({"MIN STOCK DIA", fmt("%.2f MM", p.minStockDia), Tone::Good});
  it.push_back({"MIN STOCK LENGTH", fmt("%.2f MM", p.minStockLen), Tone::Good});
  if (p.type == JobType::Gear) {
    it.push_back({"HEAD ANGLE", fmt("%.2f DEG", p.headAngle), Tone::Warn});
    it.push_back({"TOOTH DEPTH", fmt("%.3f MM", p.depth)});
    it.push_back({"X CUT", fmt("%.3f MM", p.xTarget)});
    it.push_back({"Z START / END", fmt("%.2f / %.2f", p.zStart, p.zEnd)});
    it.push_back({"B SPEED", fmt("%.0f RPM", p.rpm)});
    it.push_back({"C SPEED", fmt("%.2f RPM", p.rpm * t.starts / std::max(1L, (long)j.teeth))});
  } else {
    it.push_back({"LEAD ANGLE", fmt("%.2f DEG", p.leadAngle), Tone::Warn});
    it.push_back({"LEAD", fmt("%.3f MM", p.lead)});
    it.push_back({"DEPTH / PASS", fmt("%.3f MM", p.passDepthMm)});
    it.push_back({"PASSES", fmt("%d+1 x %d START", (int)p.passes, (int)p.starts)});
    it.push_back({"X FINAL", fmt("%.3f MM", p.xTarget)});
    it.push_back({"X SAFE", fmt("%.3f MM", p.xSafe)});
    it.push_back({"Z START / END", fmt("%.2f / %.2f", p.zStart, p.zEnd)});
    it.push_back({"C SPEED", fmt("%.1f RPM", p.rpm)});
  }
  it.push_back({"EST. TIME", minutesText(p.estMinutes)});
  return it;
}

void runJob() {
  Settings& s = Storage::settings();
  const int toolSlot = pickSlot(
      "RUN JOB", "1/2  SELECT TOOL", kToolSlots,
      [](int i, const char*& name, const char*& type) {
        const Tool& t = Storage::tool(i);
        name = t.name;
        type = kToolTypeNames[(int)t.type];
        return t.used != 0;
      },
      s.lastTool);
  if (toolSlot < 0) return;
  const int jobSlot = pickSlot(
      "RUN JOB", "2/2  SELECT JOB", kJobSlots,
      [](int i, const char*& name, const char*& type) {
        const Job& j = Storage::job(i);
        name = j.name;
        type = kJobTypeNames[(int)j.type];
        return j.used != 0;
      },
      s.lastJob);
  if (jobSlot < 0) return;
  if (s.lastTool != toolSlot || s.lastJob != jobSlot) {
    s.lastTool = toolSlot;
    s.lastJob = jobSlot;
    Storage::saveSettings();
  }

  const Tool tool = Storage::tool(toolSlot);
  const Job job = Storage::job(jobSlot);
  const Plan plan = makePlan(tool, job, s);

  std::vector<Item> items = summaryItems(tool, job, plan);
  const int startIndex = (int)items.size();
  items.push_back({plan.startAllowed() ? "START" : "START (BLOCKED)", "",
                   plan.startAllowed() ? Tone::Good : Tone::Bad});
  items.push_back({"BACK"});
  const char* badge = plan.errors ? "BLOCKED" : plan.warnings ? "WARNING" : "READY";
  const Tone tone = plan.errors ? Tone::Bad : plan.warnings ? Tone::Warn : Tone::Good;

  int selected = startIndex;
  while (true) {
    selected = choose("SUMMARY", job.type == JobType::Gear ? "GEAR HOBBING" : "WORM THREADING",
                      items, selected, badge, tone);
    if (selected != startIndex) {
      if (selected == startIndex + 1) return;
      continue;  // information rows
    }
    if (!plan.startAllowed()) {
      for (int i = 0; i < plan.noteCount; ++i)
        if (plan.notes[i].sev == Sev::Error) {
          notice("START BLOCKED", plan.notes[i].text, Tone::Bad);
          break;
        }
      continue;
    }
    if (plan.warnings && !confirm("WARNINGS - START?", "START ANYWAY")) continue;
    break;
  }

  const std::uint32_t started = millis();
  const Runner::Result r = Runner::run(tool, job, plan);
  const std::uint32_t seconds = (millis() - started) / 1000;
  const std::string time = fmt("TIME %lu:%02lu", (unsigned long)(seconds / 60),
                               (unsigned long)(seconds % 60));
  switch (r) {
    case Runner::Result::Done:
      notice("JOB COMPLETE", (std::string(job.name) + "\n" + time).c_str(), Tone::Good);
      break;
    case Runner::Result::Stopped:
      notice("JOB STOPPED", ("X RETRACTED\n" + time).c_str(), Tone::Warn);
      break;
    case Runner::Result::HomeFailed:
      notice("HOMING FAILED", "SWITCH NOT FOUND OR ABORTED\nCHECK X / Z SWITCHES", Tone::Bad);
      break;
  }
}

// ---------------------------------------------------------------- jog / home

const double kLinearSteps[] = {0.01, 0.1, 1.0, 10.0};  // mm
const double kRotarySteps[] = {1.0, 10.0, 90.0, 360.0};  // deg
const char* kAxisNames[] = {"X", "Z", "B", "C"};

std::string positionsText() {
  const Settings& s = Storage::settings();
  return fmt("X%.3f Z%.3f B%.1f C%.1f", Motion::position(AX_X) / (double)s.xStepsPerMm,
             Motion::position(AX_Z) / (double)s.zStepsPerMm,
             Motion::position(AX_B) * 360.0 / s.bStepsPerRev,
             Motion::position(AX_C) * 360.0 / s.cStepsPerRev);
}

void jogMove(int axis, double amount) {
  const Settings& s = Storage::settings();
  std::int64_t target[kAxisCount];
  for (int i = 0; i < kAxisCount; ++i) target[i] = Motion::position(i);
  double stepsPerUnit = 0;
  switch (axis) {
    case AX_X: stepsPerUnit = s.xStepsPerMm; break;
    case AX_Z: stepsPerUnit = s.zStepsPerMm; break;
    case AX_B: stepsPerUnit = s.bStepsPerRev / 360.0; break;
    default: stepsPerUnit = s.cStepsPerRev / 360.0; break;
  }
  target[axis] += std::llround(amount * stepsPerUnit);
  // Soft limits only mean something once the axis is referenced.
  if (Runner::homed()) {
    if (axis == AX_X)
      target[axis] = std::max<std::int64_t>(0, std::min(target[axis], mmToSteps(s.xMax, s.xStepsPerMm)));
    if (axis == AX_Z)
      target[axis] = std::max(mmToSteps(-s.zTravel, s.zStepsPerMm), std::min<std::int64_t>(target[axis], 0));
  }
  std::int64_t delta[kAxisCount] = {};
  delta[axis] = target[axis] - Motion::position(axis);
  if (Motion::start(target, rapidMasterRate(delta, s), s.accel)) {
    while (Motion::busy()) delay(2);
  }
  Buttons::deferRepeat();  // one press = one step, however long the move took
}

void jogMenu() {
  Motion::configure(Storage::settings());
  int axis = 0, stepIndex = 1, selected = 2, top = 0;
  bool jogging = false, dirty = true;
  Buttons::waitRelease();
  while (true) {
    const bool rotary = axis >= AX_B;
    const double step = rotary ? kRotarySteps[stepIndex] : kLinearSteps[stepIndex];
    std::vector<Item> items{
        {"AXIS", kAxisNames[axis], Tone::Accent},
        {"STEP", rotary ? fmt("%.0f DEG", step) : fmt("%.2f MM", step)},
        {"JOG", jogging ? "UP + / DOWN -" : "PRESS TO JOG", jogging ? Tone::Warn : Tone::Muted},
        {"HOME X"},
        {"HOME Z"},
        {"HOME ALL"},
        {"< BACK"}};
    const int n = (int)items.size();
    if (dirty) {
      Gui::Keys keys = selectKeys(jogging ? "DONE" : "SELECT");
      if (jogging) {
        keys.up = "+";
        keys.down = "-";
      }
      const std::string pos = positionsText();
      drawItems("JOG / HOME", pos.c_str(), items, selected, top, jogging,
                Runner::homed() ? "HOMED" : "NOT HOMED",
                Runner::homed() ? Tone::Good : Tone::Warn, keys);
      dirty = false;
    }
    const Event e = waitEvent();
    dirty = true;
    if (jogging) {
      if (e == Event::Up) jogMove(axis, +step);
      else if (e == Event::Down) jogMove(axis, -step);
      else jogging = false;
      continue;
    }
    if (e == Event::Up) selected = (selected + n - 1) % n;
    else if (e == Event::Down) selected = (selected + 1) % n;
    else {
      switch (selected) {
        case 0: axis = (axis + 1) % kAxisCount; break;
        case 1: stepIndex = (stepIndex + 1) % 4; break;
        case 2: jogging = true; break;
        case 3:
        case 4:
        case 5: {
          bool ok = true;
          if (selected != 4) ok = Runner::homeAxis(AX_X);
          if (ok && selected != 3) ok = Runner::homeAxis(AX_Z);
          if (!ok) notice("HOMING FAILED", "SWITCH NOT FOUND OR ABORTED", Tone::Bad);
          Buttons::waitRelease();
          break;
        }
        default: return;
      }
    }
    top = clampTop(selected, top, n);
  }
}

// ---------------------------------------------------------------- library file
//
// LIBRARY.TXT in the SD root, plain text, editable on a PC:
//   [TOOL 01]
//   NAME = HOB M0.5
//   TYPE = HOB
//   OUTER DIA = 30.20 MM
// Keys are the editor labels; numbers may carry their unit; choices are the
// words shown on screen. Values are clamped to the editor ranges.

constexpr const char* kLibraryPath = "/LIBRARY.TXT";

std::string trim(const std::string& s) {
  std::size_t b = 0, e = s.size();
  while (b < e && std::isspace((unsigned char)s[b])) ++b;
  while (e > b && std::isspace((unsigned char)s[e - 1])) --e;
  return s.substr(b, e - b);
}

std::string upper(std::string s) {
  for (char& c : s) c = (char)std::toupper((unsigned char)c);
  return s;
}

enum class Applied : std::uint8_t { Ok, Limited, Bad };

// Sets a field from file text. Numbers outside the editor range are limited.
Applied applyText(const Field& f, const std::string& raw) {
  const std::string text = upper(trim(raw));
  switch (f.kind) {
    case Field::Float:
    case Field::Int: {
      char* end = nullptr;
      const double v = std::strtod(text.c_str(), &end);
      if (end == text.c_str() || !std::isfinite(v)) return Applied::Bad;
      const double c = std::max(f.min, std::min(f.max, v));
      if (f.kind == Field::Float) *(float*)f.ptr = (float)c;
      else *(std::int32_t*)f.ptr = (std::int32_t)std::lround(c);
      return c == v ? Applied::Ok : Applied::Limited;
    }
    case Field::Choice: {
      const std::string word = text.substr(0, text.find(' '));
      for (int i = 0; i < f.optionCount; ++i)
        if (word == f.options[i]) {
          *(std::uint8_t*)f.ptr = (std::uint8_t)i;
          return Applied::Ok;
        }
      return Applied::Bad;
    }
    case Field::Name: {
      char* name = (char*)f.ptr;
      std::size_t n = 0;
      for (char c : text) {
        if (n >= (std::size_t)kNameLen) break;
        name[n++] = (c && std::strchr(kCharset, c)) ? c : ' ';
      }
      name[n] = '\0';
      const std::string t = trim(name);
      std::strcpy(name, t.empty() ? "NONAME" : t.c_str());
      return Applied::Ok;
    }
    default: return Applied::Bad;
  }
}

struct Block {
  bool tool = true;
  int slot = 0;  // 1-based as written in the file
  std::vector<std::pair<std::string, std::string>> values;
  const std::string* find(const char* key) const {
    for (const auto& kv : values)
      if (kv.first == key) return &kv.second;
    return nullptr;
  }
};

// Problems found while importing; the first one is shown by name.
struct ImportReport {
  int skipped = 0, limited = 0;
  std::string first;  // first skipped value, else first limited one
  bool firstIsBad = false;
  void note(Applied a, const char* kind, int slot, const char* what) {
    if (a == Applied::Ok) return;
    (a == Applied::Bad ? skipped : limited)++;
    if (first.empty() || (a == Applied::Bad && !firstIsBad)) {
      firstIsBad = a == Applied::Bad;
      first = fmt("%s %02d %s%s", kind, slot, what, a == Applied::Bad ? " ?" : " LIMITED");
    }
  }
};

// Fills `rec` from a block: TYPE first (it decides the visible fields), then
// every field of that type.
template <typename Rec, typename Build>
void applyBlock(const Block& b, const char* kind, Rec& rec, Build build, ImportReport& rep) {
  for (int pass = 0; pass < 2; ++pass) {
    for (const Field& f : build(rec)) {
      const bool isType = std::strcmp(f.label, "TYPE") == 0;
      if (isType != (pass == 0)) continue;
      if (const std::string* v = b.find(f.label)) rep.note(applyText(f, *v), kind, b.slot, f.label);
    }
  }
}

template <typename Rec, typename Build>
void writeBlock(File& file, const char* kind, int slot, Rec& rec, Build build) {
  file.printf("[%s %02d]\r\n", kind, slot + 1);
  for (const Field& f : build(rec)) {
    if (f.kind == Field::Action) continue;
    file.printf("%s = %s\r\n", f.label, trim(fieldValue(f)).c_str());
  }
  file.print("\r\n");
}

void exportLibrary() {
  if (!Board::sdRetry()) return notice("NO SD CARD", "INSERT A CARD AND TRY AGAIN", Tone::Bad);
  if (SD.exists(kLibraryPath) &&
      choose("EXPORT LIBRARY", "FILE ALREADY ON CARD",
             {{"CANCEL"}, {"OVERWRITE", "", Tone::Warn}}) != 1)
    return;
  const char* tmp = "/LIBRARY.TMP";
  SD.remove(tmp);
  File file = SD.open(tmp, FILE_WRITE);
  if (!file) return notice("EXPORT FAILED", "CANNOT WRITE TO THE CARD", Tone::Bad);
  file.print("# GEAR HOBBER LIBRARY - firmware " FW_VERSION_STRING "\r\n");
  file.print("# Edit on a PC, then SETTINGS > IMPORT LIBRARY. One [TOOL nn] or [JOB nn]\r\n");
  file.print("# block per slot (01-20). Keys and words as on screen; units optional.\r\n");
  file.print("# Missing keys keep their defaults; values are limited to the editor ranges.\r\n\r\n");
  int tools = 0, jobs = 0;
  for (int i = 0; i < kToolSlots; ++i) {
    Tool t = Storage::tool(i);
    if (!t.used) continue;
    writeBlock(file, "TOOL", i, t, toolFields);
    ++tools;
  }
  for (int i = 0; i < kJobSlots; ++i) {
    Job j = Storage::job(i);
    if (!j.used) continue;
    writeBlock(file, "JOB", i, j, jobFields);
    ++jobs;
  }
  const bool ok = file.getWriteError() == 0;
  file.close();
  if (!ok) {
    SD.remove(tmp);
    return notice("EXPORT FAILED", "CARD WRITE ERROR", Tone::Bad);
  }
  SD.remove(kLibraryPath);
  if (!SD.rename(tmp, kLibraryPath)) return notice("EXPORT FAILED", "CANNOT RENAME FILE", Tone::Bad);
  notice("EXPORT COMPLETE", fmt("%d TOOLS, %d JOBS\nLIBRARY.TXT", tools, jobs).c_str(), Tone::Good);
}

void importLibrary() {
  if (!Board::sdRetry()) return notice("NO SD CARD", "INSERT A CARD AND TRY AGAIN", Tone::Bad);
  File file = SD.open(kLibraryPath, FILE_READ);
  if (!file) return notice("NO LIBRARY FILE", "LIBRARY.TXT NOT FOUND\nON THE CARD", Tone::Warn);

  std::vector<Block> blocks;
  int badLines = 0;
  while (file.available()) {
    std::string line = trim(file.readStringUntil('\n').c_str());
    if (line.empty() || line[0] == '#') continue;
    if (line.front() == '[') {
      const std::string head = upper(trim(line.substr(1, line.find(']') - 1)));
      Block b;
      int slot = 0;
      char kind[8] = {};
      if (std::sscanf(head.c_str(), "%7s %d", kind, &slot) == 2 &&
          (std::strcmp(kind, "TOOL") == 0 || std::strcmp(kind, "JOB") == 0) && slot >= 1 &&
          slot <= (kind[0] == 'T' ? kToolSlots : kJobSlots)) {
        b.tool = kind[0] == 'T';
        b.slot = slot;
        blocks.push_back(b);
      } else {
        ++badLines;
        blocks.push_back(Block{true, 0, {}});  // swallow its lines
      }
      continue;
    }
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos || blocks.empty()) {
      ++badLines;
      continue;
    }
    blocks.back().values.emplace_back(upper(trim(line.substr(0, eq))), line.substr(eq + 1));
  }
  file.close();

  int toolCount = 0, jobCount = 0;
  for (const Block& b : blocks)
    if (b.slot) (b.tool ? toolCount : jobCount)++;
  if (toolCount + jobCount == 0)
    return notice("NOTHING TO IMPORT", "NO [TOOL nn] / [JOB nn]\nBLOCKS IN LIBRARY.TXT", Tone::Warn);

  std::string what = "FILE: ";
  if (toolCount) what += fmt("%d TOOLS ", toolCount);
  if (jobCount) what += fmt("%d JOBS", jobCount);
  if (choose("IMPORT LIBRARY?", what.c_str(),
             {{"CANCEL"}, {"REPLACE MEMORY", "", Tone::Warn}}) != 1)
    return;

  // Only the kinds present in the file replace the memory library.
  Tool tools[kToolSlots];
  Job jobs[kJobSlots];
  bool toolSeen[kToolSlots] = {}, jobSeen[kJobSlots] = {};
  ImportReport rep;
  rep.skipped = badLines;
  for (const Block& b : blocks) {
    if (!b.slot) continue;
    const int i = b.slot - 1;
    if (b.tool) {
      if (toolSeen[i]) { rep.note(Applied::Bad, "TOOL", b.slot, "TWICE"); continue; }
      toolSeen[i] = true;
      Tool t;
      std::snprintf(t.name, sizeof(t.name), "TOOL %02d", b.slot);
      applyBlock(b, "TOOL", t, toolFields, rep);
      t.used = 1;
      tools[i] = t;
    } else {
      if (jobSeen[i]) { rep.note(Applied::Bad, "JOB", b.slot, "TWICE"); continue; }
      jobSeen[i] = true;
      Job j;
      std::snprintf(j.name, sizeof(j.name), "JOB %02d", b.slot);
      applyBlock(b, "JOB", j, jobFields, rep);
      j.used = 1;
      jobs[i] = j;
    }
  }
  if (toolCount) {
    for (int i = 0; i < kToolSlots; ++i) {
      if (toolSeen[i]) {
        Storage::tool(i) = tools[i];
        Storage::saveTool(i);
      } else if (Storage::tool(i).used) {
        Storage::deleteTool(i);
      }
    }
  }
  if (jobCount) {
    for (int i = 0; i < kJobSlots; ++i) {
      if (jobSeen[i]) {
        Storage::job(i) = jobs[i];
        Storage::saveJob(i);
      } else if (Storage::job(i).used) {
        Storage::deleteJob(i);
      }
    }
  }
  const int toolsDone = (int)std::count(toolSeen, toolSeen + kToolSlots, true);
  const int jobsDone = (int)std::count(jobSeen, jobSeen + kJobSlots, true);
  std::string detail = fmt("%d TOOLS, %d JOBS", toolsDone, jobsDone);
  const bool problems = rep.skipped || rep.limited;
  if (problems) {
    detail += fmt("\n%d SKIPPED, %d LIMITED", rep.skipped, rep.limited);
    if (!rep.first.empty()) detail += "\n" + rep.first;
  }
  notice("IMPORT COMPLETE", detail.c_str(), problems ? Tone::Warn : Tone::Good);
}

// ---------------------------------------------------------------- settings

std::vector<Field> settingsFields(Settings& s) {
  std::vector<Field> f;
  f.push_back(fFloat("X STEPS/MM", &s.xStepsPerMm, 1, 20000, 0.1, 1));
  f.push_back(fFloat("Z STEPS/MM", &s.zStepsPerMm, 1, 20000, 0.1, 1));
  f.push_back(fFloat("B STEPS/REV", &s.bStepsPerRev, 1, 200000, 1, 0));
  f.push_back(fFloat("C STEPS/REV", &s.cStepsPerRev, 1, 200000, 1, 0));
  f.push_back(fFloat("X MAX (HOME)", &s.xMax, 1, 200, 0.01, 2, "MM"));
  f.push_back(fFloat("Z TRAVEL", &s.zTravel, 1, 200, 0.01, 2, "MM"));
  f.push_back(fFloat("X MAX FEED", &s.xMaxFeed, 10, 1000, 1, 0, "MM/MIN"));
  f.push_back(fFloat("Z MAX FEED", &s.zMaxFeed, 10, 1000, 1, 0, "MM/MIN"));
  f.push_back(fFloat("B MAX SPEED", &s.bMaxRpm, 10, 1000, 1, 0, "RPM"));
  f.push_back(fFloat("C MAX SPEED", &s.cMaxRpm, 1, 1000, 1, 0, "RPM"));
  f.push_back(fInt("ACCEL", &s.accel, 1000, 200000, 1000, "ST/S2"));
  f.push_back(fFloat("HOME FAST", &s.homeFast, 10, 600, 1, 0, "MM/MIN"));
  f.push_back(fFloat("HOME SLOW", &s.homeSlow, 1, 100, 1, 0, "MM/MIN"));
  f.push_back(fFloat("HOME BACKOFF", &s.homeBackoff, 5, 600, 1, 0, "MM/MIN"));
  f.push_back(fFloat("THREAD RUNOUT", &s.threadRunout, 0, 20, 0.1, 1, "MM"));
  f.push_back(fFloat("X SAFE CLEAR", &s.xSafeClear, 0.2, 10, 0.1, 1, "MM"));
  f.push_back(fInt("THREAD MAX C", &s.threadMaxRpm, 1, 200, 1, "RPM"));
  f.push_back(fChoice("INVERT X DIR", &s.dirInvert[AX_X], kNoYes, 2));
  f.push_back(fChoice("INVERT Z DIR", &s.dirInvert[AX_Z], kNoYes, 2));
  f.push_back(fChoice("INVERT B DIR", &s.dirInvert[AX_B], kNoYes, 2));
  f.push_back(fChoice("INVERT C DIR", &s.dirInvert[AX_C], kNoYes, 2));
  f.push_back(fChoice("FLIP C SYNC", &s.invSync, kNoYes, 2));
  f.push_back(fChoice("FLIP HELIX", &s.invHelix, kNoYes, 2));
  f.push_back(fChoice("FLIP THREAD HAND", &s.invThread, kNoYes, 2));
  f.push_back(fAction("EXPORT LIBRARY"));
  f.push_back(fAction("IMPORT LIBRARY"));
  f.push_back(fAction("FACTORY RESET"));
  return f;
}

void settingsMenu() {
  const std::string subtitle = "FIRMWARE V" FW_VERSION_STRING;
  while (true) {
    Settings work = Storage::settings();
    const char* action = nullptr;
    const EditResult r =
        editFields("SETTINGS", subtitle.c_str(), [&]() { return settingsFields(work); }, &action);
    if (r == EditResult::Save) {
      // Steps or travel changes move the reference: home again before cutting.
      const Settings& old = Storage::settings();
      const bool geometry = old.xStepsPerMm != work.xStepsPerMm ||
                            old.zStepsPerMm != work.zStepsPerMm || old.xMax != work.xMax ||
                            old.zTravel != work.zTravel ||
                            std::memcmp(old.dirInvert, work.dirInvert, sizeof(work.dirInvert));
      Storage::settings() = work;
      Storage::saveSettings();
      Motion::configure(work);
      if (geometry) Runner::invalidateHome();
      return;
    }
    if (r == EditResult::Cancel) return;
    // Actions leave the settings screen; unsaved edits there are dropped.
    if (std::strcmp(action, "EXPORT LIBRARY") == 0) {
      exportLibrary();
      return;
    }
    if (std::strcmp(action, "IMPORT LIBRARY") == 0) {
      importLibrary();
      return;
    }
    if (confirm("FACTORY RESET?", "RESET SETTINGS")) {
      Storage::resetSettings();
      Motion::configure(Storage::settings());
      Runner::invalidateHome();
      notice("SETTINGS RESET", "TOOLS AND JOBS KEPT", Tone::Good);
      return;
    }
  }
}

}  // namespace

void run() {
  int selected = 0;
  while (true) {
    const std::string pos = positionsText();
    selected = choose("GEAR HOBBER", pos.c_str(),
                      {{"RUN JOB", "", Tone::Good},
                       {"JOBS"},
                       {"TOOLS"},
                       {"JOG / HOME"},
                       {"SETTINGS"}},
                      selected, Runner::homed() ? "HOMED" : "NOT HOMED",
                      Runner::homed() ? Tone::Good : Tone::Warn);
    Buttons::waitRelease();
    switch (selected) {
      case 0: runJob(); break;
      case 1: jobsMenu(); break;
      case 2: toolsMenu(); break;
      case 3: jogMenu(); break;
      default: settingsMenu(); break;
    }
    Buttons::waitRelease();
  }
}

}  // namespace App
