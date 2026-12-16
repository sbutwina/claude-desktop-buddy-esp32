// Scenario tests for the buddy UI. Each scenario runs in its own process
// (firmware globals are file-statics, so there is no in-process reset).
//   ./test_ui --list        print scenario names
//   ./test_ui <name>        run one; exit 0 = pass; screenshots land in out/
#include "sim.h"
#include <stdio.h>
#include <string.h>
#include <Arduino.h>
#include <Preferences.h>
#include "hw/battery_curve.h"
#include <ArduinoJson.h>
#include <functional>

void panelSelfTest();   // src/panel.h, built with -DPANEL_SELFTEST

// Firmware globals (non-static in src/main.cpp).
extern bool menuOpen, settingsOpen, resetOpen, screenOff, responseSent, busyDimmed;
extern uint8_t batWarn;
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

// A screen tap wakes an off or battery-dimmed panel; the waking tap is swallowed (no heart).
static void touch_wakes_screen_off() {
  sim::boot(); sim::step(500);
  sim::tap(PWR);  CHECK(screenOff && sim::panelOff);
  sim::tapScreen();
  CHECK(!screenOff && !sim::panelOff);
  CHECK(!beeped(2400));               // no heart reaction
  CHECK(displayMode == NORMAL);
}

static void touch_wakes_busy_dimmed() {
  sim::usbPresent = false;            // on battery, so busy-dim can engage
  sim::boot();
  for (int i = 0; i < 7; i++)         // heartbeats go stale after 30 s: keep feeding, then idle > SCREEN_OFF_MS
    heartbeat("{\"total\":1,\"running\":1,\"waiting\":0,\"msg\":\"working\"}"), sim::step(5000);
  CHECK(busyDimmed && !screenOff);
  sim::tapScreen();
  CHECK(!busyDimmed);
  CHECK(!beeped(2400));
}

static void touch_heart_when_awake() {
  sim::boot(); sim::step(500);
  sim::tapScreen();
  CHECK(beeped(2400));
  CHECK(!screenOff && !sim::panelOff);
}

// ---- low-battery warning (low <=20%, critical <=10%, typical Li-ion curve) ----
static int chirps() { int n = 0; for (auto b : sim::beeps) n += b == 1500; return n; }
static void bat(int mV) { sim::setBattery(mV, false); }   // on battery, 1 Hz sample picks it up
static bool statsSaved() { return PrefStore::data()["buddy"].count("tok") > 0; }

static void battery_low_warning() {
  bat(3900); sim::boot(); sim::step(5000);
  CHECK(batWarn == 0 && chirps() == 0);
  sim::shot("battery_ok");
  bat(3720);                          // ~17%
  sim::step(1500);  CHECK(batWarn == 0);              // debounce: not on the first samples
  sim::step(3000);  CHECK(batWarn == 1 && chirps() == 1);
  sim::step(5000);  CHECK(chirps() == 1);             // one chirp only
  sim::shot("battery_low");
}

static void battery_critical() {
  bat(3720); sim::boot(); sim::step(5000);
  CHECK(batWarn == 1 && chirps() == 1);
  CHECK(!statsSaved());               // low does not save
  bat(3680);                          // ~8%
  sim::step(5000);
  CHECK(batWarn == 2 && chirps() == 2);
  CHECK(statsSaved());                // saved before the PMU cuts power
  sim::step(5000);  CHECK(chirps() == 2);
  sim::shot("battery_critical");
}

static void battery_hysteresis() {
  bat(3720); sim::boot(); sim::step(5000);
  CHECK(batWarn == 1);
  bat(3740); sim::step(5000);         // ~22%: above 20% but below 25%
  CHECK(batWarn == 1 && chirps() == 1);
  bat(3760); sim::step(3000);         // ~27%
  CHECK(batWarn == 0);
  bat(3680); sim::step(5000);         // critical (jumps straight from ok: one chirp)
  CHECK(batWarn == 2 && chirps() == 2);
  bat(3700); sim::step(5000);         // ~12%: still critical
  CHECK(batWarn == 2);
  bat(3720); sim::step(3000);         // ~17%: back to low, no chirp
  CHECK(batWarn == 1 && chirps() == 2);
}

static void battery_usb_clears() {
  bat(3720); sim::boot(); sim::step(5000);
  CHECK(batWarn == 1);
  sim::setBattery(3720, true, false); sim::step(1200);   // plugged in
  CHECK(batWarn == 0);
  bat(3720); sim::step(5000);
  CHECK(batWarn == 1);
  sim::setBattery(3720, false, true); sim::step(1200);   // charging
  CHECK(batWarn == 0);
}

// A battery-dimmed screen is woken by a new warning; a sag glitch does not trigger one.
static void battery_busy_dim() {
  bat(3900); sim::boot();
  for (int i = 0; i < 7; i++)
    heartbeat("{\"total\":1,\"running\":1,\"waiting\":0,\"msg\":\"working\"}"), sim::step(5000);
  CHECK(busyDimmed);
  bat(3720); sim::step(1500); CHECK(batWarn == 0 && busyDimmed);
  sim::step(3000);
  CHECK(batWarn == 1 && !busyDimmed);                  // woke
  for (int i = 0; i < 8; i++)
    heartbeat("{\"total\":1,\"running\":1,\"waiting\":0,\"msg\":\"working\"}"), sim::step(5000);
  CHECK(busyDimmed && batWarn == 1);                   // dims again, glyph in the dots-only path
  sim::shot("battery_busy_dim");
}

static void battery_screen_off_stays_off() {
  bat(3900); sim::boot(); sim::step(500);
  sim::tap(PWR);  CHECK(screenOff);
  bat(3720); sim::step(5000);
  CHECK(batWarn == 1 && screenOff && sim::panelOff);
}

static void battery_curve() {
  CHECK(battMvToPct(4200) == 100 && battMvToPct(4300) == 100);
  CHECK(battMvToPct(3750) == 25 && battMvToPct(3690) == 10 && battMvToPct(3270) == 0);
  CHECK(battMvToPct(3000) == 0 && battMvToPct(0) == 0);
  CHECK(battMvToPct(3740) > 20 && battMvToPct(3740) < 25);
  int prev = -1;
  for (int mV = 3000; mV <= 4300; mV++) {
    int p = battMvToPct(mV);
    CHECK(p >= prev && p >= 0 && p <= 100);
    prev = p;
  }
}

// Eyeball the glyph (forced on) against every screen for collisions.
static void battery_glyph_screens() {
  bat(3680); sim::boot(); sim::step(5000);
  CHECK(batWarn == 2);
  sim::shot("bat_home");
  // clock face: RTC synced, no sessions
  sim::serialIn("{\"time\":[1767268800,0]}"); sim::step(3000);
  heartbeat("{\"total\":0,\"running\":0,\"waiting\":0,\"msg\":\"idle\"}");
  sim::step(3000);   sim::shot("bat_clock");
  sim::tap(KEY);  CHECK(displayMode == PET);  sim::shot("bat_pet");
  sim::tap(KEY);
  sim::tap(BOOT); CHECK(displayMode == INFO);
  for (int i = 0; i < 7; i++) { sim::shot((std::string("bat_info") + (char)('0' + i)).c_str()); sim::tap(BOOT); }
  sim::tap(KEY);  sim::tap(KEY);  CHECK(displayMode == NORMAL);   // INFO -> PET -> NORMAL
  sim::hold(KEY, 700);  CHECK(menuOpen);  sim::shot("bat_menu");
  sim::tap(BOOT);       CHECK(settingsOpen);  sim::shot("bat_settings");
  sim::hold(KEY, 700);  CHECK(!menuOpen && !settingsOpen);
  heartbeat(PROMPT);    sim::shot("bat_approval");
}

// ---- USB web panel (src/panel.h) ------------------------------------------------
static void panel_escape() { panelSelfTest(); }

// Send one line, step the firmware, return the Serial reply line carrying `ack` (parsed).
static std::string s_lastReply;
static JsonDocument ask(const char* json, const char* ack) {
  Serial.out.clear();
  sim::serialIn(json);
  sim::step(300);
  JsonDocument doc;
  std::string key = std::string("\"ack\":\"") + ack + "\"";
  size_t pos = 0;
  while (pos < Serial.out.size()) {
    size_t e = Serial.out.find('\n', pos);
    if (e == std::string::npos) e = Serial.out.size();
    std::string line = Serial.out.substr(pos, e - pos);
    if (line.find(key) != std::string::npos) { s_lastReply = line; deserializeJson(doc, line); break; }
    pos = e + 1;
  }
  return doc;
}

static void panel_state() {
  sim::boot(); sim::step(500);
  heartbeat(R"({"total":1,"running":1,"waiting":0,"msg":"x","entries":["say \"hi\" C:\\tmp"]})");
  JsonDocument r = ask(R"({"cmd":"panel_state"})", "panel_state");
  printf("  panel_state line: %s\n", s_lastReply.c_str());
  CHECK(r["ok"] == true);
  JsonObject d = r["data"];
  CHECK(!d["st"].isNull() && !d["s"].isNull() && !d["dev"].isNull() && !d["cfg"].isNull());
  CHECK(!strcmp(d["lines"][0] | "", "say \"hi\" C:\\tmp"));      // quote + backslash survive the round trip
  CHECK(d["s"]["run"] == 1 && d["cfg"]["rotation"] == 180 && d["cfg"]["sound"] == true);
  int g = d["g"];
  JsonDocument r2 = ask((std::string("{\"cmd\":\"panel_state\",\"g\":") + std::to_string(g) + "}").c_str(), "panel_state");
  CHECK(!r2["data"].isNull() && r2["data"]["lines"].isNull());   // unchanged lineGen: no lines
  CHECK(r2["data"]["p"].isNull());                               // no prompt pending
}

// Page polling is not a bridge heartbeat: the device must still say "not connected".
static void panel_not_connected() {
  sim::boot(); sim::step(500);
  for (int i = 0; i < 3; i++) ask(R"({"cmd":"panel_state"})", "panel_state");
  JsonDocument r = ask(R"({"cmd":"panel_state"})", "panel_state");
  CHECK(r["data"]["s"]["conn"] == false);
  CHECK(!strcmp(r["data"]["s"]["via"] | "", "none"));
}

static void panel_btn() {
  sim::boot(); sim::step(500);
  // hold KEY opens the menu, like sim::hold(KEY, 700); a second press while one is in flight is refused
  Serial.out.clear();
  sim::serialIn(R"({"cmd":"panel_btn","btn":"key","hold":true})");
  sim::serialIn(R"({"cmd":"panel_btn","btn":"pwr"})");
  sim::step(300);
  CHECK(Serial.out.find("{\"ack\":\"panel_btn\",\"ok\":true}") != std::string::npos);
  CHECK(Serial.out.find("{\"ack\":\"panel_btn\",\"ok\":false}") != std::string::npos);
  sim::step(1000);
  CHECK(menuOpen && menuSel == 0);
  JsonDocument r = ask(R"({"cmd":"panel_btn","btn":"pwr"})", "panel_btn");   // PWR = cursor up at 180 deg
  CHECK(r["ok"] == true);
  sim::step(200);
  CHECK(menuSel == 5);
  CHECK(ask(R"({"cmd":"panel_btn","btn":"nope"})", "panel_btn")["ok"] == false);
  // BOOT tap from the home screen opens INFO, same as sim::tap(BOOT)
  sim::hold(KEY, 700); CHECK(!menuOpen);
  ask(R"({"cmd":"panel_btn","btn":"boot"})", "panel_btn"); sim::step(200);
  CHECK(displayMode == INFO);
}

static void panel_pwr_hold_refused() {
  sim::boot(); sim::step(500);
  CHECK(ask(R"({"cmd":"panel_btn","btn":"pwr","hold":true})", "panel_btn")["ok"] == false);
  sim::step(2000);
  CHECK(!sim::powerOffCalled);
  CHECK(ask(R"({"cmd":"panel_btn","btn":"pwr"})", "panel_btn")["ok"] == true);   // tap still fine
  CHECK(!strcmp(ask(R"({"cmd":"panel_bogus\"x"})", "panel_unknown")["ack"] | "", "panel_unknown"));
}

static void panel_set() {
  sim::boot(); sim::step(500);
  CHECK(ask(R"({"cmd":"panel_set","idx":2})", "panel_set")["ok"] == true);   // sound toggle
  JsonDocument r = ask(R"({"cmd":"panel_state"})", "panel_state");
  CHECK(r["data"]["cfg"]["sound"] == false);
  CHECK(ask(R"({"cmd":"panel_set","idx":10})", "panel_set")["ok"] == false); // opens a submenu: refused
  CHECK(ask(R"({"cmd":"panel_set","idx":11})", "panel_set")["ok"] == false); // "back": refused
  CHECK(ask(R"({"cmd":"panel_set"})", "panel_set")["ok"] == false);
  CHECK(!resetOpen);
}

static void panel_decide() {
  sim::boot(); heartbeat(PROMPT);
  CHECK(ask(R"({"cmd":"panel_decide","id":"req_old","decision":"once"})", "panel_decide")["ok"] == false);
  CHECK(sim::bleOut.empty() && !responseSent);
  CHECK(ask(R"({"cmd":"panel_decide","id":"req_abc","decision":"maybe"})", "panel_decide")["ok"] == false);
  JsonDocument s0 = ask(R"({"cmd":"panel_state"})", "panel_state");
  CHECK(!strcmp(s0["data"]["p"]["id"] | "", "req_abc") && s0["data"]["p"]["sent"] == false);
  CHECK(ask(R"({"cmd":"panel_decide","id":"req_abc","decision":"once"})", "panel_decide")["ok"] == true);
  CHECK(sim::bleOut.find("\"decision\":\"once\"") != std::string::npos && sim::bleOut.find("req_abc") != std::string::npos);
  CHECK(responseSent && beeped(2400));
  JsonDocument s1 = ask(R"({"cmd":"panel_state"})", "panel_state");
  CHECK(s1["data"]["pet"]["appr"] == 1);
  CHECK(ask(R"({"cmd":"panel_decide","id":"req_abc","decision":"once"})", "panel_decide")["ok"] == false);   // already answered
}

static void panel_btn_prompt_refused() {
  sim::boot(); heartbeat(PROMPT);
  CHECK(ask(R"({"cmd":"panel_btn","btn":"key"})", "panel_btn")["ok"] == false);
  CHECK(ask(R"({"cmd":"panel_btn","btn":"boot","hold":true})", "panel_btn")["ok"] == false);
  sim::step(1500);
  CHECK(sim::bleOut.empty() && !responseSent);
  CHECK(ask(R"({"cmd":"panel_state"})", "panel_state")["data"]["pet"]["appr"] == 0);
  CHECK(ask(R"({"cmd":"panel_btn","btn":"pwr"})", "panel_btn")["ok"] == true);   // PWR is not a prompt button
  sim::step(300);
  CHECK(ask(R"({"cmd":"panel_decide","id":"req_abc","decision":"deny"})", "panel_decide")["ok"] == true);
  sim::step(300);
  CHECK(ask(R"({"cmd":"panel_btn","btn":"key"})", "panel_btn")["ok"] == true);   // prompt answered: works again
}

static void panel_beeps() {
  sim::boot(); heartbeat(PROMPT);                   // prompt arrival chirps (1200, 80)
  JsonDocument r = ask(R"({"cmd":"panel_state","b":0})", "panel_state");
  bool found = false;
  for (JsonArray q : r["data"]["b"]["q"].as<JsonArray>()) found |= (q[0] == 1200 && q[1] == 80);
  CHECK(found && r["data"]["b"]["n"].as<int>() >= 1);
  int n = r["data"]["b"]["n"];
  JsonDocument r2 = ask((std::string("{\"cmd\":\"panel_state\",\"b\":") + std::to_string(n) + "}").c_str(), "panel_state");
  CHECK(r2["data"]["b"]["q"].as<JsonArray>().size() == 0);
}

static void panel_reset_acks_first() {
  sim::boot(); sim::step(500);
  CHECK(ask(R"({"cmd":"panel_reset","item":"bogus"})", "panel_reset")["ok"] == false);
  JsonDocument r = ask(R"({"cmd":"panel_reset","item":"char"})", "panel_reset");
  CHECK(r["ok"] == true);                           // ack was written (before the restart)
  CHECK(ESP.restarted);
}


static void panel_total_wide() {   // bridge total > 255 used to stay 0 (uint8_t)
  sim::boot();
  heartbeat(R"({"total":460,"running":2,"waiting":1,"msg":"x"})");
  JsonDocument r = ask(R"({"cmd":"panel_state"})", "panel_state");
  CHECK(r["data"]["s"]["tot"] == 460 && r["data"]["s"]["run"] == 2);
}

static std::string setv(int idx, const char* val) {   // returns "ok"/"no" from the reply
  std::string c = "{\"cmd\":\"panel_set\",\"idx\":" + std::to_string(idx) + (val ? std::string(",\"val\":") + val : "") + "}";
  JsonDocument r = ask(c.c_str(), "panel_set");
  return r["ok"] == true ? "ok" : r["ok"] == false ? "no" : "none";
}
static int writes() { return PrefStore::writes; }
static JsonDocument stateNow() { return ask(R"({"cmd":"panel_state"})", "panel_state"); }
static JsonDocument bkNow() { return ask(R"({"cmd":"panel_backup"})", "panel_backup"); }   // ["data"] is the backup

static void panel_set_val() {
  sim::boot(); sim::step(500);
  int w = writes();
  CHECK(setv(0, "2") == "ok");  CHECK(stateNow()["data"]["cfg"]["brightness"] == 2);  CHECK(writes() == w);   // live only
  CHECK(setv(0, "5") == "no");  CHECK(setv(0, "-1") == "no");  CHECK(setv(0, "true") == "no");
  CHECK(stateNow()["data"]["cfg"]["brightness"] == 2);
  size_t nb = sim::beeps.size();
  CHECK(setv(1, "40") == "ok"); CHECK(stateNow()["data"]["cfg"]["volume"] == 40 && writes() == w + 1 && sim::beeps.size() == nb + 1);
  w = writes();
  CHECK(setv(1, "40") == "ok"); CHECK(writes() == w);                               // same value: no write
  CHECK(setv(1, "30") == "no"); CHECK(setv(1, "120") == "no"); CHECK(stateNow()["data"]["cfg"]["volume"] == 40);
  CHECK(setv(2, "false") == "ok" && writes() == w + 1);
  CHECK(setv(2, "1") == "no");  CHECK(setv(2, "\"true\"") == "no");
  CHECK(setv(3, "false") == "ok"); CHECK(setv(4, "false") == "ok"); CHECK(setv(5, "false") == "ok"); CHECK(setv(8, "false") == "ok");
  JsonObject c = stateNow()["data"]["cfg"];
  JsonDocument s0 = stateNow(); JsonObject cf = s0["data"]["cfg"];
  CHECK(cf["sound"] == false && cf["bluetooth"] == false && cf["led"] == false && cf["transcript"] == false && cf["uptime"] == false);
  CHECK(setv(6, "2") == "ok" && setv(6, "3") == "no");
  CHECK(setv(9, "270") == "ok" && sim::rotation == 3);
  CHECK(setv(9, "0") == "ok" && sim::rotation == 0);
  CHECK(setv(9, "90") == "no" && setv(9, "2") == "no" && sim::rotation == 0);
  w = writes();
  CHECK(setv(7, "3") == "ok" && writes() == w + 1);
  CHECK(setv(7, "3") == "ok" && writes() == w + 1);
  CHECK(setv(7, "-1") == "no");                    // no GIF installed in the harness
  CHECK(setv(7, "18") == "no" && setv(7, "-2") == "no");
  JsonDocument s1 = stateNow(); JsonObject c1 = s1["data"]["cfg"];
  CHECK(c1["pet"] == 3 && c1["rotation"] == 0 && c1["clock_rot"] == 2);
  CHECK(setv(10, "1") == "no" && setv(11, "1") == "no" && !resetOpen);
  CHECK(setv(2, nullptr) == "ok");                                                  // no val: cycles back to true
  CHECK(stateNow()["data"]["cfg"]["sound"] == true);
}

static void panel_pets_list() {
  sim::boot(); sim::step(500);
  JsonDocument r = ask(R"({"cmd":"panel_state"})", "panel_state");
  printf("  full state bytes: %zu\n", s_lastReply.size());
  JsonArray p = r["data"]["pets"];
  CHECK(p.size() == 18 && !strcmp(p[0] | "", "capybara"));
  JsonDocument d = ask(R"({"cmd":"panel_state","g":0})", "panel_state");
  CHECK(d["data"]["pets"].isNull());
}

static void panel_mute() {
  sim::boot(); sim::step(500);
  JsonDocument r = ask(R"({"cmd":"panel_state","b":0})", "panel_state");
  CHECK(r["data"]["b"]["mute"] == false);
  r = ask(R"({"cmd":"panel_state","b":0,"mute":true})", "panel_state");
  CHECK(r["data"]["b"]["mute"] == true);
  size_t nb = sim::beeps.size(); int n0 = r["data"]["b"]["n"];
  CHECK(setv(1, "40") == "ok");                     // feedback beep 1800
  CHECK(sim::beeps.size() == nb);                   // hardware silent
  r = ask((std::string("{\"cmd\":\"panel_state\",\"b\":") + std::to_string(n0) + ",\"mute\":true}").c_str(), "panel_state");
  CHECK(r["data"]["b"]["q"].as<JsonArray>().size() == 1 && r["data"]["b"]["q"][0][0] == 1800);   // browser still hears it
  sim::step(5200);                                  // page "closed": mute lapses
  CHECK(setv(1, "80") == "ok" && sim::beeps.size() == nb + 1);
  ask(R"({"cmd":"panel_state","mute":true})", "panel_state");
  r = ask(R"({"cmd":"panel_state","mute":false})", "panel_state");
  CHECK(r["data"]["b"]["mute"] == false);
}

// ---- backup / restore ----------------------------------------------------------------
static std::string restoreCmd(const std::string& data) { return "{\"cmd\":\"panel_restore\",\"data\":" + data + "}"; }
static bool restore(const std::string& data) {
  std::string c = restoreCmd(data);
  return ask(c.c_str(), "panel_restore")["ok"] == true;
}
static std::string dump(JsonVariant v) { std::string o; serializeJson(v, o); return o; }

static void panel_backup_restore() {
  sim::boot(); sim::step(500);
  setv(1, "20"); setv(2, "false"); setv(6, "1"); setv(9, "270"); setv(7, "5");
  // seed stats/names through restore itself (the only writer reachable from the harness)
  JsonDocument seed = bkNow(); JsonObject d = seed["data"];
  d["stats"]["appr"] = 42; d["stats"]["deny"] = 7; d["stats"]["tok"] = 123456; d["stats"]["lvl"] = 2; d["stats"]["nap"] = 999;
  d["stats"]["vel"][0] = 11; d["stats"]["vel"][7] = 88; d["stats"]["vidx"] = 3; d["stats"]["vcnt"] = 8;
  d["pet"] = "Zed"; d["own"] = "Ann \xE2\x82\xAC";
  CHECK(restore(dump(d)));
  JsonDocument bk1 = bkNow();
  std::string saved = dump(bk1["data"]);
  printf("  panel_backup line (%zu bytes): %s\n", s_lastReply.size(), s_lastReply.c_str());
  CHECK(saved.find("\"v\":1") != std::string::npos && saved.find("Zed") != std::string::npos && saved.find("\"tok\":123456") != std::string::npos);
  // mutate everything
  setv(1, "100"); setv(2, "true"); setv(6, "0"); setv(9, "0"); setv(7, "9");
  CHECK(restore("{\"v\":1,\"stats\":{\"nap\":4,\"appr\":1,\"deny\":2,\"vel\":[0,0,0,0,0,0,0,0],\"vidx\":0,\"vcnt\":0,\"lvl\":0,\"tok\":3},"
                "\"cfg\":{\"sound\":true,\"bt\":true,\"led\":true,\"hud\":true,\"clockRot\":0,\"uptime\":true,\"rot\":0,\"vol\":100},"
                "\"pet\":\"Other\",\"own\":\"Bob\",\"species\":9}"));
  CHECK(dump(bkNow()["data"]) != saved);
  CHECK(restore(saved));
  CHECK(dump(bkNow()["data"]) == saved);                          // everything is back
  JsonDocument st = stateNow(); JsonObject c = st["data"]["cfg"];
  CHECK(c["volume"] == 20 && c["sound"] == false && c["clock_rot"] == 1 && c["rotation"] == 270 && c["pet"] == 5 && sim::rotation == 3);
  CHECK(!strcmp(st["data"]["dev"]["pet"] | "", "Zed") && st["data"]["pet"]["appr"] == 42);
  // really in NVS (reboot reads it back)
  auto& nvs = PrefStore::data()["buddy"];
  uint8_t sp; memcpy(&sp, nvs["species"].data(), 1);
  CHECK(sp == 5 && nvs["petname"] == "Zed" && nvs.count("tok") && nvs.count("s_vol"));
}

static void panel_restore_rejects() {
  sim::boot(); sim::step(500);
  setv(1, "20");
  JsonDocument g0 = bkNow(); std::string good = dump(g0["data"]);
  auto mutate = [&](const std::function<void(JsonDocument&)>& f) {
    JsonDocument d; deserializeJson(d, good); f(d); return dump(d);
  };
  std::vector<std::pair<const char*, std::string>> bads = {
    {"version", mutate([](JsonDocument& d){ d["v"] = 2; })},
    {"no version", mutate([](JsonDocument& d){ d.remove("v"); })},
    {"missing stat", mutate([](JsonDocument& d){ d["stats"].remove("tok"); })},
    {"stat type", mutate([](JsonDocument& d){ d["stats"]["appr"] = "x"; })},
    {"appr range", mutate([](JsonDocument& d){ d["stats"]["appr"] = 70000; })},
    {"neg", mutate([](JsonDocument& d){ d["stats"]["nap"] = -1; })},
    {"vel len", mutate([](JsonDocument& d){ d["stats"]["vel"].remove(0); })},
    {"vel range", mutate([](JsonDocument& d){ d["stats"]["vel"][2] = 65536; })},
    {"vidx", mutate([](JsonDocument& d){ d["stats"]["vidx"] = 8; })},
    {"vcnt", mutate([](JsonDocument& d){ d["stats"]["vcnt"] = 9; })},
    {"lvl", mutate([](JsonDocument& d){ d["stats"]["lvl"] = 256; })},
    {"bool type", mutate([](JsonDocument& d){ d["cfg"]["sound"] = 1; })},
    {"vol", mutate([](JsonDocument& d){ d["cfg"]["vol"] = 101; })},
    {"rot", mutate([](JsonDocument& d){ d["cfg"]["rot"] = 90; })},
    {"clockRot", mutate([](JsonDocument& d){ d["cfg"]["clockRot"] = 3; })},
    {"pet too long", mutate([](JsonDocument& d){ d["pet"] = "123456789012345678901234"; })},
    {"owner too long", mutate([](JsonDocument& d){ d["own"] = "12345678901234567890123456789012"; })},
    {"pet type", mutate([](JsonDocument& d){ d["pet"] = 5; })},
    {"species range", mutate([](JsonDocument& d){ d["species"] = 99; })},
    {"species gif", mutate([](JsonDocument& d){ d["species"] = -1; })},   // no GIF installed (last-checked field)
    {"no cfg", mutate([](JsonDocument& d){ d.remove("cfg"); })},
  };
  // Make live state differ from the good backup so any stray write would be visible.
  setv(1, "100");
  JsonDocument before = bkNow(); std::string beforeS = dump(before["data"]);
  auto snap = PrefStore::data(); int w = writes();
  for (auto& b : bads) {
    bool ok = restore(b.second);
    if (ok || writes() != w || PrefStore::data() != snap || dump(bkNow()["data"]) != beforeS) {
      printf("  FAIL bad case: %s\n", b.first); fails++; }
  }
  CHECK(ask(R"({"cmd":"panel_restore"})", "panel_restore")["ok"] == false);
  CHECK(ask(R"({"cmd":"panel_restore","data":5})", "panel_restore")["ok"] == false);
  CHECK(writes() == w);
  CHECK(restore(good));                                // and the good one still works
  CHECK(stateNow()["data"]["cfg"]["volume"] == 20);
}

static void panel_backup_fits() {
  sim::boot(); sim::step(500);
  std::string mx = "{\"v\":1,\"stats\":{\"nap\":4294967295,\"appr\":65535,\"deny\":65535,"
      "\"vel\":[65535,65535,65535,65535,65535,65535,65535,65535],\"vidx\":7,\"vcnt\":8,\"lvl\":255,\"tok\":4294967295},"
      "\"cfg\":{\"sound\":false,\"bt\":false,\"led\":false,\"hud\":false,\"clockRot\":2,\"uptime\":false,\"rot\":270,\"vol\":100},"
      "\"pet\":\"abcdefghijklmnopqrstuvw\",\"own\":\"abcdefghijklmnopqrstuvwxyz01234\",\"species\":17,\"cues\":[";
  for (int i = 0; i < 8; i++) mx += std::string(i ? "," : "") + "[[6000,1000],[6000,1000],[6000,1000]]";   // widest cues
  mx += "]}";
  CHECK(restore(mx));                                  // arrives through the real _LineBuf<1024>
  std::string bk = dump(bkNow()["data"]);
  CHECK(bk == mx);                                     // device re-emits exactly what it was given
  std::string cmd = restoreCmd(bk);
  printf("  maximal restore command: %zu bytes (line buffer 1023)\n", cmd.size());
  CHECK(cmd.size() < 1023);
}


// ---- sound cues ---------------------------------------------------------------------
static JsonArray cuesOf(JsonDocument& st) { return st["data"]["cues"].as<JsonArray>(); }
static std::string cueCmd(int i, const char* t) { return "{\"cmd\":\"panel_cue\",\"i\":" + std::to_string(i) + ",\"t\":" + t + "}"; }
static bool cueAck(const std::string& c) { return ask(c.c_str(), "panel_cue")["ok"] == true; }

static void panel_cues() {
  sim::boot(); sim::step(500);
  JsonDocument st = stateNow(); JsonArray cu = cuesOf(st);
  CHECK(cu.size() == 8 && !strcmp(cu[0]["n"] | "", "approve") && dump(cu[0]["t"]) == "[[2400,60]]" && cu[0]["def"] == true);
  CHECK(dump(cu[5]["t"]) == "[[400,95],[480,35]]" && dump(cu[2]["t"]) == "[[1800,30]]" && dump(cu[7]["t"]) == "[[1500,70]]");
  JsonDocument d = ask(R"({"cmd":"panel_state","g":0})", "panel_state");
  CHECK(d["data"]["cues"].isNull());                                    // delta poll: omitted
  // default sounds unchanged at the call sites: finished = two tones
  heartbeat(R"({"total":1,"running":1,"waiting":0,"msg":"x"})");
  sim::beeps.clear();
  heartbeat(R"({"total":1,"running":0,"waiting":0,"msg":"x"})");
  CHECK(sim::beeps.size() >= 2 && sim::beeps[0] == 400 && sim::beeps[1] == 480);
  // set a cue: one blob write, new tones play, persisted across boot
  int w = writes();
  CHECK(cueAck(cueCmd(0, "[[1000,20],[2000,30],[3000,40]]")));
  CHECK(writes() == w + 1);
  st = stateNow(); cu = cuesOf(st);
  CHECK(dump(cu[0]["t"]) == "[[1000,20],[2000,30],[3000,40]]" && cu[0]["def"] == false && cu[1]["def"] == true);
  sim::boot(); sim::step(500);
  st = stateNow(); CHECK(dump(cuesOf(st)[0]["t"]) == "[[1000,20],[2000,30],[3000,40]]");
  heartbeat(PROMPT); sim::step(300);
  sim::beeps.clear();
  CHECK(ask(R"({"cmd":"panel_decide","id":"req_abc","decision":"once"})", "panel_decide")["ok"] == true);
  CHECK(sim::beeps.size() == 3 && sim::beeps[0] == 1000 && sim::beeps[1] == 2000 && sim::beeps[2] == 3000);
  // invalid cues: ack false, nothing written, nothing changed
  std::vector<std::string> bads = {
    cueCmd(8, "[[1000,50]]"), cueCmd(-1, "[[1000,50]]"), cueCmd(1, "[]"), cueCmd(1, "[[1000,50],[1000,50],[1000,50],[1000,50]]"),
    cueCmd(1, "[[99,50]]"), cueCmd(1, "[[6001,50]]"), cueCmd(1, "[[1000,9]]"), cueCmd(1, "[[1000,1001]]"),
    cueCmd(1, "[[0,50]]"), cueCmd(1, "[[1000]]"), cueCmd(1, "[[1000,50,1]]"), cueCmd(1, "[[\"a\",50]]"),
    cueCmd(1, "[[-5,50]]"), cueCmd(1, "5"),
    "{\"cmd\":\"panel_cue\",\"i\":1}", "{\"cmd\":\"panel_cue\",\"i\":\"1\",\"t\":[[1000,50]]}" };
  auto snap = PrefStore::data(); w = writes();
  for (auto& b : bads) if (cueAck(b)) { printf("  FAIL accepted: %s\n", b.c_str()); fails++; }
  CHECK(writes() == w && PrefStore::data() == snap);
  // reset: back to default, one write
  CHECK(cueAck("{\"cmd\":\"panel_cue\",\"i\":0,\"reset\":true}") && writes() == w + 1);
  st = stateNow(); CHECK(dump(cuesOf(st)[0]["t"]) == "[[2400,60]]" && cuesOf(st)[0]["def"] == true);
  CHECK(!cueAck("{\"cmd\":\"panel_cue\",\"i\":9,\"reset\":true}"));
  for (int i = 0; i < 8; i++) CHECK(cueAck(cueCmd(i, "[[6000,1000],[6000,1000],[6000,1000]]")));
  st = stateNow(); CHECK(st["ok"] == true && cuesOf(st).size() == 8 && st["data"]["x"]["a"] == 0);   // widest table still fits the state buffer
}

static void panel_cues_backup() {
  sim::boot(); sim::step(500);
  CHECK(cueAck(cueCmd(2, "[[900,15],[1100,15]]")));
  JsonDocument bk = bkNow(); std::string saved = dump(bk["data"]);
  CHECK(bk["data"]["cues"].size() == 8 && dump(bk["data"]["cues"][2]) == "[[900,15],[1100,15]]");
  CHECK(cueAck("{\"cmd\":\"panel_cue\",\"i\":2,\"reset\":true}"));
  CHECK(dump(bkNow()["data"]) != saved);
  CHECK(restore(saved) && dump(bkNow()["data"]) == saved);          // round trip
  sim::boot(); sim::step(500);
  JsonDocument st = stateNow(); CHECK(dump(cuesOf(st)[2]["t"]) == "[[900,15],[1100,15]]");   // persisted
  // old backup without cues: restores, cues untouched
  JsonDocument old; deserializeJson(old, saved); old.remove("cues");
  CHECK(restore(dump(old)));
  st = stateNow(); CHECK(dump(cuesOf(st)[2]["t"]) == "[[900,15],[1100,15]]");
  // any bad cue rejects the whole restore, nothing written
  auto snap = PrefStore::data(); int w = writes();
  for (int bad = 0; bad < 4; bad++) {
    JsonDocument d; deserializeJson(d, saved);
    if (bad == 0) d["cues"][7][0][0] = 7000;
    if (bad == 1) d["cues"].remove(7);
    if (bad == 2) d["cues"][3] = JsonArray();
    if (bad == 3) d["cues"] = 5;
    d["stats"]["appr"] = 1;   // would be visible if anything was written
    if (restore(dump(d)) || writes() != w || PrefStore::data() != snap) { printf("  FAIL bad cue restore %d\n", bad); fails++; }
  }
}

static const struct { const char* name; void (*fn)(); } SCENARIOS[] = {
  {"boot_idle", boot_idle}, {"busy_heartbeat", busy_heartbeat}, {"mode_cycle", mode_cycle},
  {"menu_rot180", menu_rot180}, {"menu_rot0", menu_rot0}, {"settings_rotation", settings_rotation},
  {"approve", approve}, {"deny", deny}, {"attention_border", attention_border},
  {"pwr_ignored_in_prompt", pwr_ignored_in_prompt}, {"pwr_hold_powers_off", pwr_hold_powers_off},
  {"wake_swallows_press", wake_swallows_press}, {"touch_wakes_screen_off", touch_wakes_screen_off},
  {"touch_wakes_busy_dimmed", touch_wakes_busy_dimmed}, {"touch_heart_when_awake", touch_heart_when_awake},
  {"battery_low_warning", battery_low_warning}, {"battery_critical", battery_critical},
  {"battery_hysteresis", battery_hysteresis}, {"battery_usb_clears", battery_usb_clears},
  {"battery_busy_dim", battery_busy_dim}, {"battery_screen_off_stays_off", battery_screen_off_stays_off},
  {"battery_curve", battery_curve}, {"battery_glyph_screens", battery_glyph_screens},
  {"panel_escape", panel_escape}, {"panel_state", panel_state}, {"panel_not_connected", panel_not_connected},
  {"panel_btn", panel_btn}, {"panel_pwr_hold_refused", panel_pwr_hold_refused}, {"panel_set", panel_set}, {"panel_decide", panel_decide}, {"panel_btn_prompt_refused", panel_btn_prompt_refused},
  {"panel_beeps", panel_beeps}, {"panel_reset_acks_first", panel_reset_acks_first},
  {"panel_total_wide", panel_total_wide}, {"panel_set_val", panel_set_val}, {"panel_pets_list", panel_pets_list},
  {"panel_mute", panel_mute}, {"panel_backup_restore", panel_backup_restore}, {"panel_restore_rejects", panel_restore_rejects},
  {"panel_backup_fits", panel_backup_fits}, {"panel_cues", panel_cues}, {"panel_cues_backup", panel_cues_backup},
};

int main(int argc, char** argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s --list | <scenario>\n", argv[0]); return 2; }
  if (!strcmp(argv[1], "--list")) { for (auto& s : SCENARIOS) puts(s.name); return 0; }
  for (auto& s : SCENARIOS)
    if (!strcmp(argv[1], s.name)) { s.fn(); return fails ? 1 : 0; }
  fprintf(stderr, "unknown scenario %s\n", argv[1]);
  return 2;
}
