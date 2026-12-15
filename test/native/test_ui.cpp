// Scenario tests for the buddy UI. Each scenario runs in its own process
// (firmware globals are file-statics, so there is no in-process reset).
//   ./test_ui --list        print scenario names
//   ./test_ui <name>        run one; exit 0 = pass; screenshots land in out/
#include "sim.h"
#include <stdio.h>
#include <string.h>
#include <Arduino.h>

// Firmware globals (non-static in src/main.cpp).
extern bool menuOpen, settingsOpen, resetOpen, screenOff, responseSent;
extern uint8_t menuSel, settingsSel, displayMode, infoPage;

using sim::BOOT; using sim::KEY; using sim::PWR;
enum { NORMAL = 0, PET = 1, INFO = 2 };   // DisplayMode

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("  FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static const char* PROMPT =
    "{\"total\":1,\"running\":0,\"waiting\":1,\"msg\":\"approve: Bash\","
    "\"prompt\":{\"id\":\"req_abc\",\"tool\":\"Bash\",\"hint\":\"rm -rf /tmp/x\"}}";
static void heartbeat(const char* json) { sim::serialIn(json); sim::step(300); }
static bool beeped(uint16_t f) { for (auto b : sim::beeps) if (b == f) return true; return false; }

static void boot_idle() {
  sim::boot(); sim::step(3000);
  CHECK(!menuOpen && !settingsOpen && !screenOff && displayMode == NORMAL);
  CHECK(sim::rotation == 2);          // fresh-install default (MADCTL 0xC0)
  sim::shot("boot_idle");
}

static void busy_heartbeat() {
  sim::boot();
  heartbeat("{\"total\":2,\"running\":2,\"waiting\":0,\"msg\":\"working\"}");
  sim::step(1500);
  CHECK(beeped(1000));                // "busy started" chirp
  sim::shot("busy");
}

static void mode_cycle() {
  sim::boot(); sim::step(500);
  sim::tap(KEY);  CHECK(displayMode == PET);
  sim::tap(KEY);  CHECK(displayMode == NORMAL);
  sim::tap(BOOT); CHECK(displayMode == INFO && infoPage == 0);
  sim::shot("info_page0");
  for (int i = 1; i <= 7; i++) { sim::tap(BOOT); CHECK(infoPage == i % 7); }   // wraps after 7
}

// PWR/KEY cursor direction flips with panel rotation (README "Controls").
static void menu_nav(bool rot0) {
  if (rot0) sim::seedUChar("buddy", "s_rot", 0);
  sim::boot(); sim::step(500);
  CHECK(sim::rotation == (rot0 ? 0 : 2));
  sim::hold(KEY, 700);
  CHECK(menuOpen && menuSel == 0);
  sim::shot(rot0 ? "menu_rot0" : "menu_rot180");
  sim::tap(PWR);  CHECK(menuSel == (rot0 ? 1 : 5));   // 180: up (wraps); 0: down
  sim::tap(KEY);  CHECK(menuSel == 0);                // opposite direction
  sim::hold(KEY, 700);                                // hold KEY = close
  CHECK(!menuOpen);
}
static void menu_rot180() { menu_nav(false); }
static void menu_rot0()   { menu_nav(true); }

static void settings_rotation() {
  sim::boot(); sim::step(500);
  sim::hold(KEY, 700);
  sim::tap(BOOT);                     // "settings"
  CHECK(settingsOpen);
  for (int i = 0; i < 3; i++) sim::tap(PWR);   // up x3 from 0: back(11) reset(10) rotation(9)
  CHECK(settingsSel == 9);
  sim::shot("settings");
  uint8_t before = sim::rotation;
  sim::tap(BOOT);
  CHECK(sim::rotation != before);
}

static void approve() {
  sim::boot(); heartbeat(PROMPT);
  CHECK(beeped(1200));                // attention chirp
  sim::shot("approval");
  sim::tap(KEY);
  CHECK(sim::bleOut.find("\"decision\":\"once\"") != std::string::npos);
  CHECK(sim::bleOut.find("req_abc") != std::string::npos);
  CHECK(responseSent && beeped(2400));
}

static void deny() {
  sim::boot(); heartbeat(PROMPT);
  sim::tap(BOOT);
  CHECK(sim::bleOut.find("\"decision\":\"deny\"") != std::string::npos);
  CHECK(responseSent && beeped(600));
}

static void attention_border() {
  sim::boot(); heartbeat(PROMPT);
  bool on = false;
  for (int i = 0; i < 20; i++) { sim::step(100); on |= sim::borderAlert; }
  CHECK(on);                          // red border flash requested during a prompt
}

// Regression: a PWR tap must not blank the screen while a prompt is open.
static void pwr_ignored_in_prompt() {
  sim::boot(); heartbeat(PROMPT);
  sim::tap(PWR);
  CHECK(!screenOff && !sim::panelOff && !responseSent);
}

static void pwr_hold_powers_off() {
  sim::boot(); sim::step(500);
  sim::hold(PWR, 1000); CHECK(!sim::powerOffCalled);   // under the 1.2 s threshold
  sim::hold(PWR, 1300); CHECK(sim::powerOffCalled);
}

// A press that wakes a slept screen only wakes it.
static void wake_swallows_press() {
  sim::boot(); sim::step(500);
  sim::tap(PWR);  CHECK(screenOff && sim::panelOff);
  sim::tap(KEY);
  CHECK(!screenOff && !sim::panelOff);
  CHECK(displayMode == NORMAL);       // KEY tap was swallowed, not "show stats"
}

static const struct { const char* name; void (*fn)(); } SCENARIOS[] = {
  {"boot_idle", boot_idle}, {"busy_heartbeat", busy_heartbeat}, {"mode_cycle", mode_cycle},
  {"menu_rot180", menu_rot180}, {"menu_rot0", menu_rot0}, {"settings_rotation", settings_rotation},
  {"approve", approve}, {"deny", deny}, {"attention_border", attention_border},
  {"pwr_ignored_in_prompt", pwr_ignored_in_prompt}, {"pwr_hold_powers_off", pwr_hold_powers_off},
  {"wake_swallows_press", wake_swallows_press},
};

int main(int argc, char** argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s --list | <scenario>\n", argv[0]); return 2; }
  if (!strcmp(argv[1], "--list")) { for (auto& s : SCENARIOS) puts(s.name); return 0; }
  for (auto& s : SCENARIOS)
    if (!strcmp(argv[1], s.name)) { s.fn(); return fails ? 1 : 0; }
  fprintf(stderr, "unknown scenario %s\n", argv[1]);
  return 2;
}
