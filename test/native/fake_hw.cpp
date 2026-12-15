// Fake implementations of the hw/* layer, BLE bridge and character renderer,
// so src/main.cpp can run on the host. Mirrors the *semantics* of the real
// drivers (edge-detected buttons, canvas push) but touches no hardware.
#include "sim.h"
#include <Arduino.h>
#include <Preferences.h>
#include <Arduino_GFX_Library.h>
#include "hw/hw.h"
#include "hw/battery_curve.h"
#include "ble_bridge.h"
#include "character.h"
#include <stdio.h>
#include <sys/stat.h>

// ---- clock ----------------------------------------------------------------
static uint32_t g_ms = 0;
uint32_t millis() { return g_ms; }
void delay(uint32_t ms) { g_ms += ms ? ms : 1; }

// ---- sim state --------------------------------------------------------------
namespace sim {
std::string bleOut;
std::vector<uint16_t> beeps;
uint8_t rotation = 0xFF;
bool usbPresent = true;
int g_mV = 4000;
bool g_charging = false;
bool panelOff = false, powerOffCalled = false, borderAlert = false;
uint32_t frames = 0;
}
static bool g_rawKey[3];
static bool g_rawTouch = false;
static int g_rawX = 92, g_rawY = 112;
static std::vector<uint16_t> g_frame;

// ---- display ------------------------------------------------------------------
static Arduino_Canvas* g_canvas = nullptr;
bool hwDisplayInit() {
  g_canvas = new Arduino_Canvas(HW_W, HW_H, nullptr);
  g_canvas->begin(GFX_SKIP_OUTPUT_BEGIN);
  return true;
}
Arduino_Canvas* hwCanvas() { return g_canvas; }
void hwDisplayPush() {
  uint16_t* fb = g_canvas->getFramebuffer();
  g_frame.assign(fb, fb + HW_W * HW_H);
  sim::frames++;
}
void hwDisplayBrightness(uint8_t) {}
void hwDisplaySleep(bool off) { sim::panelOff = off; }
void hwDisplaySetRotation(uint8_t idx) { sim::rotation = idx; }

// ---- input ----------------------------------------------------------------------
static HwBtn s_a, s_b, s_boot;
static HwTouch s_tp;
bool HwBtn::pressedFor(uint32_t ms) { return isPressed && (millis() - pressedAt) >= ms; }
static void scan(HwBtn& b, bool pressed) {   // same edge logic as hw/input.cpp
  b.wasPressed  = pressed && !b.isPressed;
  b.wasReleased = !pressed && b.isPressed;
  if (b.wasPressed) b.pressedAt = millis();
  b.isPressed = pressed;
}
bool hwInputInit() { return true; }
void hwInputUpdate() {
  scan(s_a, g_rawKey[0]); scan(s_b, g_rawKey[1]); scan(s_boot, g_rawKey[2]);
  // same edge semantics as hw/input.cpp scanTouch
  s_tp.justPressed  = g_rawTouch && !s_tp.down;
  s_tp.justReleased = !g_rawTouch && s_tp.down;
  if (g_rawTouch) { s_tp.x = g_rawX; s_tp.y = g_rawY; }
  s_tp.down = g_rawTouch;
}
HwBtn& hwBtnA() { return s_a; }
HwBtn& hwBtnB() { return s_b; }
HwBtn& hwBtnBoot() { return s_boot; }
const HwTouch& hwTouch() { return s_tp; }
bool hwTouchIrqPending() { return false; }

// ---- power / imu / rtc / audio / border ------------------------------------------
bool hwPowerInit() { return true; }
HwBattery hwBattery() { return HwBattery{sim::g_mV, 0, battMvToPct(sim::g_mV), sim::usbPresent, sim::g_charging, 25}; }  // default on USB: never auto-offs
void hwPowerOff() { sim::powerOffCalled = true; }
XPowersPMU* hwPmuRef() { return nullptr; }
bool hwImuInit() { return true; }
void hwImuAccel(float* ax, float* ay, float* az) { *ax = 0; *ay = 0; *az = 1.0f; }  // face-up, still
bool hwRtcInit() { return true; }
static HwTime g_rtc; static bool g_rtcSet = false;
bool hwRtcRead(HwTime* t) { if (!g_rtcSet) return false; *t = g_rtc; return true; }
bool hwRtcWrite(const HwTime& t) { g_rtc = t; g_rtcSet = true; return true; }
bool hwAudioInit() { return true; }
void hwBeep(uint16_t f, uint16_t) { sim::beeps.push_back(f); }
void hwAudioSetVolume(uint8_t) {}
void hwBorderAlert(bool on) { sim::borderAlert = on; }
bool hwExpanderInit() { return true; }
void hwExpanderResetSequence() {}
void hwInit() { hwDisplayInit(); }

// ---- BLE bridge stub -----------------------------------------------------------------
void bleInit(const char*) {}
bool bleConnected() { return false; }
bool bleSecure() { return false; }
uint32_t blePasskey() { return 0; }
void bleClearBonds() {}
size_t bleAvailable() { return 0; }
int bleRead() { return -1; }
size_t bleWrite(const uint8_t* d, size_t n) { sim::bleOut.append((const char*)d, n); return n; }

// ---- character (GIF) stub: no pack installed, so the ASCII buddies render ---------------
static Palette g_pal = { 0xC2A6, 0x0000, 0xFFFF, 0x8410, 0x0000 };  // same defaults as character.cpp
bool characterInit(const char*) { return false; }
bool characterLoaded() { return false; }
void characterSetState(uint8_t) {}
void characterTick() {}
void characterInvalidate() {}
void characterClose() {}
void characterSetPeek(bool) {}
void characterRenderTo(Arduino_GFX*, int, int) {}
const Palette& characterPalette() { return g_pal; }

// ---- sim API -------------------------------------------------------------------------------
namespace sim {
void setBattery(int mV, bool usb, bool charging) { g_mV = mV; usbPresent = usb; g_charging = charging; }
void boot() { setup(); }
void step(uint32_t ms) { uint32_t end = g_ms + ms; while (g_ms < end) loop(); }
void setKey(Key k, bool down) { g_rawKey[k] = down; }
void setTouch(bool down, int x, int y) { g_rawTouch = down; g_rawX = x; g_rawY = y; }
void tapScreen(uint32_t holdMs) { setTouch(true); step(holdMs); setTouch(false); step(80); }
void tap(Key k, uint32_t holdMs) { setKey(k, true); step(holdMs); setKey(k, false); step(80); }
void hold(Key k, uint32_t ms) { setKey(k, true); step(ms); setKey(k, false); step(80); }
void serialIn(const char* line) { for (const char* p = line; *p; p++) Serial.in.push_back(*p); Serial.in.push_back('\n'); }
void seedUChar(const char* ns, const char* key, uint8_t v) { Preferences p; p.begin(ns); p.putUChar(key, v); p.end(); }

// ---- PNG (stored/uncompressed deflate: no zlib dependency) ------------------------------------
static uint32_t crc32(const uint8_t* d, size_t n, uint32_t c = 0) {
  static uint32_t t[256]; static bool init = false;
  if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t r = i; for (int k = 0; k < 8; k++) r = (r & 1) ? 0xEDB88320u ^ (r >> 1) : r >> 1; t[i] = r; } init = true; }
  c = ~c; while (n--) c = t[(c ^ *d++) & 0xFF] ^ (c >> 8); return ~c;
}
static void be32(std::string& s, uint32_t v) { for (int i = 3; i >= 0; i--) s.push_back((char)(v >> (8 * i))); }
static void chunk(FILE* f, const char* type, const std::string& data) {
  std::string c = std::string(type, 4) + data, len; be32(len, (uint32_t)data.size());
  fwrite(len.data(), 1, 4, f); fwrite(c.data(), 1, c.size(), f);
  std::string crc; be32(crc, crc32((const uint8_t*)c.data(), c.size())); fwrite(crc.data(), 1, 4, f);
}
void shot(const char* name) {
  const int S = 3, W = HW_W * S, H = HW_H * S;
  std::string raw;
  for (int y = 0; y < H; y++) {
    raw.push_back(0);
    for (int x = 0; x < W; x++) {
      uint16_t c = g_frame.empty() ? 0 : g_frame[(y / S) * HW_W + (x / S)];
      raw.push_back((char)(((c >> 11) & 31) * 255 / 31));
      raw.push_back((char)(((c >> 5) & 63) * 255 / 63));
      raw.push_back((char)((c & 31) * 255 / 31));
    }
  }
  std::string z = "\x78\x01"; uint32_t a = 1, b = 0;
  for (unsigned char ch : raw) { a = (a + ch) % 65521; b = (b + a) % 65521; }
  for (size_t i = 0; i < raw.size(); i += 65535) {
    size_t n = std::min<size_t>(65535, raw.size() - i);
    z.push_back(i + n >= raw.size() ? 1 : 0);
    z.push_back((char)(n & 255)); z.push_back((char)(n >> 8));
    z.push_back((char)(~n & 255)); z.push_back((char)((~n >> 8) & 255));
    z.append(raw, i, n);
  }
  be32(z, (b << 16) | a);
  std::string ihdr; be32(ihdr, W); be32(ihdr, H); ihdr += std::string("\x08\x02\x00\x00\x00", 5);
  mkdir("out", 0755);
  std::string path = std::string("out/") + name + ".png";
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return;
  fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
  chunk(f, "IHDR", ihdr); chunk(f, "IDAT", z); chunk(f, "IEND", "");
  fclose(f);
}
}  // namespace sim
