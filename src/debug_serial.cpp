#include "debug_serial.h"

#include <Arduino.h>
#include <SD.h>

#include <vector>

#include "board.h"

namespace DebugSerial {
namespace {

bool g_stop = false;
bool g_fakeHome = false;
char g_key = 0;

std::uint16_t rgb565(std::uint32_t argb) {
  const std::uint32_t r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
  return (std::uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

std::uint32_t crc32(std::uint32_t crc, const std::uint8_t* p, std::size_t n) {
  crc = ~crc;
  while (n--) {
    crc ^= *p++;
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

bool readExact(std::uint8_t* dst, std::size_t n, std::uint32_t timeoutMs) {
  std::size_t got = 0;
  std::uint32_t last = millis();
  while (got < n) {
    const int avail = Serial.available();
    if (avail > 0) {
      got += Serial.readBytes(dst + got, std::min<std::size_t>((std::size_t)avail, n - got));
      last = millis();
    } else if (millis() - last > timeoutMs) {
      return false;
    } else {
      delay(1);
    }
  }
  return true;
}

// "W<name> <size>\n" then <size> bytes in chunks of kChunk; each chunk is
// acknowledged with "@@K\n" after it is on the card. Written to <name>.part and
// renamed at the end: "@@DONE <size> <crc32 hex>\n" or "@@ERR <reason>\n".
void writeFile() {
  constexpr std::size_t kChunk = 4096;
  Serial.setTimeout(2000);
  String hdr = Serial.readStringUntil('\n');
  hdr.trim();
  const int sp = hdr.lastIndexOf(' ');
  if (sp <= 0) { Serial.println("@@ERR header"); return; }
  String name = hdr.substring(0, sp);
  const long size = hdr.substring(sp + 1).toInt();
  if (!name.startsWith("/")) name = "/" + name;
  if (!Board::sdReady() || size <= 0) { Serial.println("@@ERR sd"); return; }
  const String part = name + ".part";
  SD.remove(part);
  File f = SD.open(part, FILE_WRITE);
  if (!f) { Serial.println("@@ERR open"); return; }
  std::vector<std::uint8_t> buf(kChunk);
  std::uint32_t crc = 0;
  long done = 0;
  Serial.println("@@K");  // ready for the first chunk
  while (done < size) {
    const std::size_t n = (std::size_t)std::min<long>((long)kChunk, size - done);
    if (!readExact(buf.data(), n, 3000)) { f.close(); SD.remove(part); Serial.println("@@ERR timeout"); return; }
    if (f.write(buf.data(), n) != n) { f.close(); SD.remove(part); Serial.println("@@ERR write"); return; }
    crc = crc32(crc, buf.data(), n);
    done += (long)n;
    Serial.println("@@K");
  }
  f.close();
  SD.remove(name);
  if (!SD.rename(part, name)) { Serial.println("@@ERR rename"); return; }
  Serial.printf("@@DONE %ld %08lx\n", done, (unsigned long)crc);
}

// "L": "@@FILE <name> <size>" lines, then "@@END".
void listFiles() {
  if (Board::sdReady()) {
    File root = SD.open("/");
    for (File e = root ? root.openNextFile() : File(); e; e = root.openNextFile())
      Serial.printf("@@FILE %s %u\n", e.name(), (unsigned)e.size());
    if (root) root.close();
  }
  Serial.println("@@END");
}

// "G<name>\n": "@@DATA <size>\n" + the file bytes, or "@@ERR open".
void readFile() {
  Serial.setTimeout(2000);
  String name = Serial.readStringUntil('\n');
  name.trim();
  if (!name.startsWith("/")) name = "/" + name;
  File f = Board::sdReady() ? SD.open(name, FILE_READ) : File();
  if (!f) { Serial.println("@@ERR open"); return; }
  Serial.printf("@@DATA %u\n", (unsigned)f.size());
  std::uint8_t buf[512];
  int n;
  while ((n = f.read(buf, sizeof(buf))) > 0) Serial.write(buf, n);
  f.close();
  Serial.flush();
}

// "X<name>\n": delete a file.
void removeFile() {
  Serial.setTimeout(2000);
  String name = Serial.readStringUntil('\n');
  name.trim();
  if (!name.startsWith("/")) name = "/" + name;
  Serial.println(Board::sdReady() && SD.remove(name) ? "@@OK" : "@@ERR remove");
}

void drain() {  while (Serial.available() > 0) {
    const int c = Serial.read();
    switch (c) {
      case 'u': case 'd': case 'o': case 'l':
        g_key = (char)c;
        g_stop = true;  // any key also stops a running job
        break;
      case 'x': g_stop = true; break;
      case 'p': dumpFrame(); break;
      case 'H':
        g_fakeHome = !g_fakeHome;
        Serial.printf("[DBG] simulated homing %s\n", g_fakeHome ? "ON" : "OFF");
        break;
      case 'W': writeFile(); break;
      case 'L': listFiles(); break;
      case 'X': removeFile(); break;
      case 'G': readFile(); break;
      case 'R': Serial.println("@@REBOOT"); Serial.flush(); delay(100); ESP.restart(); break;
      default: break;
    }
  }
}

}  // namespace

char poll() {
  drain();
  const char k = g_key;
  g_key = 0;
  if (k) g_stop = false;  // consumed as a key, not as a stop
  return k;
}

bool stopPending() {
  drain();
  const bool s = g_stop;
  g_stop = false;
  return s;
}

bool fakeHome() {
  drain();
  return g_fakeHome;
}

void dumpFrame() {
  const std::uint32_t* f = Board::display().frame();
  if (!f) {
    Serial.println("@@FRAME 0 0 0");
    return;
  }
  constexpr int n = HW::ILI9341Display::WIDTH * HW::ILI9341Display::HEIGHT;
  std::vector<std::uint8_t> out;
  out.reserve(32768);
  int i = 0;
  while (i < n) {
    const std::uint16_t c = rgb565(f[i]);
    int run = 1;
    while (i + run < n && run < 255 && rgb565(f[i + run]) == c) ++run;
    out.push_back((std::uint8_t)run);
    out.push_back((std::uint8_t)(c & 0xff));
    out.push_back((std::uint8_t)(c >> 8));
    i += run;
  }
  Serial.printf("@@FRAME %d %d %u\n", HW::ILI9341Display::WIDTH, HW::ILI9341Display::HEIGHT,
                (unsigned)out.size());
  Serial.write(out.data(), out.size());
  Serial.flush();
}

}  // namespace DebugSerial
