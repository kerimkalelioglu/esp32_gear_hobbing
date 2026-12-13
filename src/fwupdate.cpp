#include "fwupdate.h"

#include <Arduino.h>
#include <SD.h>
#include <Update.h>

#include <vector>

#include "board.h"
#include "buttons.h"
#include "gui.h"
#include "version.h"

namespace FwUpdate {
namespace {

constexpr std::uint32_t kMinImageBytes = 0x1000;
constexpr int kEspImageMagic = 0xE9;
constexpr unsigned long kPromptTimeoutMs = 30000;
constexpr std::size_t kChunkBytes = 4096;

void show(const char* title, const char* detail, Gui::Tone tone) {
  Gui::Keys k;
  k.up = nullptr;
  k.ok = nullptr;
  k.down = nullptr;
  Gui::message(title, detail, tone, k);
}

String baseName(const String& path) {
  const int slash = path.lastIndexOf('/');
  return slash >= 0 ? path.substring(slash + 1) : path;
}

// fw_v<a>_<b>_<c>[_tag].bin ordering: numeric fields compare as numbers.
bool versionLess(const String& lhs, const String& rhs) {
  auto fields = [](const String& file, std::vector<String>& out) {
    String core = file;
    core.toLowerCase();
    core = core.substring(4, core.length() - 4);
    int begin = 0;
    for (int i = 0; i <= (int)core.length(); ++i) {
      if (i == (int)core.length() || core[i] == '_') {
        out.push_back(core.substring(begin, i));
        begin = i + 1;
      }
    }
  };
  auto numeric = [](const String& f) {
    if (f.length() == 0) return false;
    for (unsigned i = 0; i < f.length(); ++i)
      if (!isDigit(f[i])) return false;
    return true;
  };
  std::vector<String> a, b;
  fields(lhs, a);
  fields(rhs, b);
  for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
    const bool an = numeric(a[i]), bn = numeric(b[i]);
    if (an && bn) {
      if (a[i].toInt() != b[i].toInt()) return a[i].toInt() < b[i].toInt();
    } else if (an != bn) {
      return an;
    } else if (a[i] != b[i]) {
      return a[i] < b[i];
    }
  }
  return a.size() < b.size();
}

bool findImageName(String& name) {
  if (!Board::sdReady()) return false;
  File root = SD.open("/");
  if (!root) return false;
  String best;
  for (File e = root.openNextFile(); e; e = root.openNextFile()) {
    if (e.isDirectory()) continue;
    const String candidate = baseName(String(e.name()));
    String lower = candidate;
    lower.toLowerCase();
    if (lower.startsWith("fw_v") && lower.endsWith(".bin") &&
        (best.length() == 0 || versionLess(best, candidate)))
      best = candidate;
  }
  root.close();
  if (best.length() == 0) return false;
  name = best;
  return true;
}

bool imageValid(const String& path, std::uint32_t& size) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  size = (std::uint32_t)f.size();
  const int first = f.read();
  f.close();
  return size >= kMinImageBytes && first == kEspImageMagic;
}

}  // namespace

bool imagePresent() {
  String name;
  std::uint32_t size = 0;
  return findImageName(name) && imageValid("/" + name, size);
}

void promptAndApply() {
  String name;
  if (!findImageName(name)) return;
  const String path = "/" + name;
  std::uint32_t size = 0;
  if (!imageValid(path, size)) return;

  const String detail = name + "\nRUNNING V" FW_VERSION_STRING;
  Gui::Keys keys;
  keys.up = nullptr;
  keys.ok = "FLASH";
  keys.down = "SKIP";
  Gui::message("FIRMWARE FOUND", detail.c_str(), Gui::Tone::Warn, keys);

  Buttons::waitRelease();
  const unsigned long startedAt = millis();
  while (true) {
    const Buttons::Event e = Buttons::poll();
    if (e == Buttons::Event::OkShort) break;
    if (e == Buttons::Event::Down) return;
    if (millis() - startedAt >= kPromptTimeoutMs) return;
    delay(10);
  }

  File file = SD.open(path, FILE_READ);
  if (!file || !Update.begin(size)) {
    if (file) file.close();
    show("UPDATE BLOCKED", "IMAGE DOES NOT FIT\nOLD FIRMWARE KEPT", Gui::Tone::Bad);
    delay(2500);
    return;
  }
  std::vector<std::uint8_t> buffer(kChunkBytes);
  std::uint32_t written = 0, lastShown = 0;
  bool failed = false;
  while (written < size) {
    const int n = file.read(buffer.data(), buffer.size());
    if (n <= 0) break;
    if (Update.write(buffer.data(), (size_t)n) != (size_t)n) {
      failed = true;
      break;
    }
    written += (std::uint32_t)n;
    if (written - lastShown >= 32768 || written == size) {
      Gui::progress("UPDATING FIRMWARE", name.c_str(), written, size);
      lastShown = written;
    }
    delay(0);
  }
  file.close();
  if (failed || written != size || !Update.end(true)) {
    Update.abort();
    show("UPDATE FAILED", "OLD FIRMWARE KEPT", Gui::Tone::Bad);
    delay(2500);
    return;
  }
  SD.remove(path + ".bak");
  SD.rename(path, path + ".bak");  // do not prompt again on the next boot
  show("UPDATE COMPLETE", "REBOOTING...", Gui::Tone::Good);
  delay(1500);
  ESP.restart();
}

}  // namespace FwUpdate
