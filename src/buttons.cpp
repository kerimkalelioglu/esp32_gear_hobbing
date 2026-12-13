#include "buttons.h"

#include "debug_serial.h"
#include "pins.h"

namespace Buttons {
namespace {

constexpr std::uint32_t kDebounceMs = 30;
constexpr std::uint32_t kRepeatDelayMs = 450;
constexpr std::uint32_t kRepeatMs = 110;
constexpr std::uint32_t kFastAfterMs = 2000;
constexpr std::uint32_t kFastRepeatMs = 45;
constexpr std::uint32_t kLongPressMs = 800;

struct Key {
  int pin;
  bool raw = false;
  bool stable = false;
  std::uint32_t changedAt = 0;
  std::uint32_t pressedAt = 0;
  std::uint32_t nextRepeat = 0;
  bool longFired = false;
};

Key g_up{Pins::BTN_UP}, g_ok{Pins::BTN_OK}, g_down{Pins::BTN_DOWN};

// Returns +1 on a debounced press edge, -1 on a release edge, 0 otherwise.
int update(Key& k, std::uint32_t now) {
  const bool pressed = digitalRead(k.pin) == LOW;
  if (pressed != k.raw) {
    k.raw = pressed;
    k.changedAt = now;
  }
  if (now - k.changedAt < kDebounceMs || pressed == k.stable) return 0;
  k.stable = pressed;
  if (pressed) {
    k.pressedAt = now;
    k.nextRepeat = now + kRepeatDelayMs;
    k.longFired = false;
    return 1;
  }
  return -1;
}

bool repeatDue(Key& k, std::uint32_t now) {
  if (!k.stable || (std::int32_t)(now - k.nextRepeat) < 0) return false;
  const bool fast = now - k.pressedAt >= kFastAfterMs;
  k.nextRepeat = now + (fast ? kFastRepeatMs : kRepeatMs);
  return true;
}

}  // namespace

void begin() {
  pinMode(Pins::BTN_UP, INPUT);
  pinMode(Pins::BTN_OK, INPUT);
  pinMode(Pins::BTN_DOWN, INPUT);
}

Event poll() {
  switch (DebugSerial::poll()) {
    case 'u': return Event::Up;
    case 'd': return Event::Down;
    case 'o': return Event::OkShort;
    case 'l': return Event::OkLong;
    default: break;
  }
  const std::uint32_t now = millis();
  const int up = update(g_up, now);
  const int down = update(g_down, now);
  const int ok = update(g_ok, now);

  if (up > 0) return Event::Up;
  if (down > 0) return Event::Down;
  if (repeatDue(g_up, now)) return Event::Up;
  if (repeatDue(g_down, now)) return Event::Down;

  if (g_ok.stable && !g_ok.longFired && now - g_ok.pressedAt >= kLongPressMs) {
    g_ok.longFired = true;
    return Event::OkLong;
  }
  if (ok < 0) {
    const bool wasLong = g_ok.longFired;
    g_ok.longFired = false;
    if (!wasLong) return Event::OkShort;
  }
  return Event::None;
}

std::uint32_t repeatHeldMs() {
  const std::uint32_t now = millis();
  if (g_up.stable) return now - g_up.pressedAt;
  if (g_down.stable) return now - g_down.pressedAt;
  return 0;
}

bool anyRaw() {
  if (DebugSerial::stopPending()) return true;
  return digitalRead(Pins::BTN_UP) == LOW || digitalRead(Pins::BTN_OK) == LOW ||
         digitalRead(Pins::BTN_DOWN) == LOW;
}

void deferRepeat() {
  const std::uint32_t now = millis();
  for (Key* k : {&g_up, &g_down}) {
    k->pressedAt = now;
    k->nextRepeat = now + kRepeatDelayMs;
  }
}

void waitRelease() {
  std::uint32_t releasedAt = millis();
  while (millis() - releasedAt < 60) {
    if (anyRaw()) releasedAt = millis();
    delay(5);
  }
  const std::uint32_t now = millis();
  for (Key* k : {&g_up, &g_ok, &g_down}) {
    k->raw = false;
    k->stable = false;
    k->changedAt = now;
    k->longFired = false;
  }
}

}  // namespace Buttons
