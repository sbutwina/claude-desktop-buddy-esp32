#pragma once
// USB Web Serial control panel: device side. Header-only, file-static, single
// TU (include from main.cpp only, after drawHUD and respondPrompt). Commands
// arrive on the same Serial JSON line stream as the desktop bridge's USB mode
// (data.h _applyJson -> panelCommand) and every reply goes to Serial ONLY,
// never bleWrite. Physical USB access is the trust boundary: no auth.
#include <assert.h>

// ---- a. JSON string escaper ------------------------------------------------
// Writes a JSON string body (no quotes) into dst, always NUL-terminated, never
// splits an escape at cap. Bytes >= 0x80 pass through (UTF-8 stays UTF-8; a cap
// cut can still end mid-codepoint, the browser decoder substitutes U+FFFD).
static size_t jsonEsc(char* dst, size_t cap, const char* src) {
  if (!cap) return 0;
  size_t n = 0;
  for (; src && *src; src++) {
    unsigned char c = (unsigned char)*src;
    char t[7]; size_t l;
    if (c == '"' || c == '\\') { t[0] = '\\'; t[1] = (char)c; l = 2; }
    else if (c == '\n') { memcpy(t, "\\n", 2); l = 2; }
    else if (c == '\r') { memcpy(t, "\\r", 2); l = 2; }
    else if (c == '\t') { memcpy(t, "\\t", 2); l = 2; }
    else if (c < 0x20)  { l = (size_t)snprintf(t, sizeof(t), "\\u%04x", c); }
    else { t[0] = (char)c; l = 1; }
    if (n + l > cap - 1) break;
    memcpy(dst + n, t, l); n += l;
  }
  dst[n] = 0;
  return n;
}

#ifdef PANEL_SELFTEST
void panelSelfTest() {   // non-static so test_ui.cpp can call it
  char b[32];
  assert(jsonEsc(b, sizeof(b), "a\"b") == 4 && !strcmp(b, "a\\\"b"));
  assert(!strcmp(b, "a\\\"b"));
  jsonEsc(b, sizeof(b), "a\\b");          assert(!strcmp(b, "a\\\\b"));
  jsonEsc(b, sizeof(b), "x\n\ty\x01");    assert(!strcmp(b, "x\\n\\ty\\u0001"));
  jsonEsc(b, sizeof(b), "\xE2\x82\xAC");  assert(!strcmp(b, "\xE2\x82\xAC"));   // euro sign survives
  size_t n = jsonEsc(b, 3, "a\"b");       assert(n == 1 && !strcmp(b, "a"));    // would split \" -> stop before it
  n = jsonEsc(b, 4, "a\"b");              assert(n == 3 && !strcmp(b, "a\\\""));
  assert(jsonEsc(b, 0, "x") == 0);
}
#endif

// ---- b. Beep ring ------------------------------------------------------------
struct PanelBeep { uint16_t f, d; };
static PanelBeep s_beeps[8];
static uint32_t  s_beepSeq = 0;
static void panelNoteBeep(uint16_t f, uint16_t d) { s_beeps[s_beepSeq++ & 7] = { f, d }; }

// ---- d. Virtual buttons --------------------------------------------------------
// Applied right after hwInputUpdate() each loop(), by overwriting the HwBtn the
// UI consumers read. Tap = press on one iteration, release on the next. Hold =
// stay pressed until the consumers' own long-press threshold (LONG_MS, or
// PWR_LONG_MS for PWR) has been satisfied on one iteration, then release.
static uint8_t  s_pbBtn = 0;     // 0 none, 1 pwr, 2 key, 3 boot
static uint8_t  s_pbPhase = 0;   // 0 press next, 1 holding/release next, 2 release next
static bool     s_pbHold = false;
static HwBtn& pbRef() { return s_pbBtn == 1 ? hwBtnA() : s_pbBtn == 2 ? hwBtnB() : hwBtnBoot(); }

static void panelBtnApply() {
  if (!s_pbBtn) return;
  HwBtn& b = pbRef();
  uint32_t now = millis();
  uint32_t thr = (s_pbBtn == 1) ? PWR_LONG_MS : LONG_MS;
  if (s_pbPhase == 0) {
    b.isPressed = true; b.wasPressed = true; b.wasReleased = false; b.pressedAt = now;
    s_pbPhase = 1;
    return;
  }
  b.wasPressed = false;
  if (s_pbPhase == 1 && s_pbHold) {
    b.isPressed = true; b.wasReleased = false;
    if (now - b.pressedAt >= thr) s_pbPhase = 2;   // consumers see pressedFor(thr) this iteration
    return;
  }
  b.isPressed = false; b.wasReleased = true;       // release edge
  s_pbBtn = 0; s_pbPhase = 0;
}

// ---- c. State JSON -------------------------------------------------------------
static char   s_state[2560];
static size_t s_sn;
static bool   s_sovf;

static void sapp(const char* fmt, ...) {
  if (s_sovf) return;
  va_list a; va_start(a, fmt);
  int k = vsnprintf(s_state + s_sn, sizeof(s_state) - s_sn, fmt, a);
  va_end(a);
  if (k < 0 || (size_t)k >= sizeof(s_state) - s_sn) s_sovf = true; else s_sn += (size_t)k;
}
// Append an escaped string body. Running out of room is caught by the next sapp()
// (jsonEsc leaves 1 byte for NUL, which no sapp of >= 1 char can fit).
static void sesc(const char* s) {
  if (s_sovf) return;
  s_sn += jsonEsc(s_state + s_sn, sizeof(s_state) - s_sn, s);
}

static void panelBuildState(int reqG, bool haveB, uint32_t reqB) {
  s_sn = 0; s_sovf = false;
  HwBattery hb = hwBattery();
  Settings& cs = settings();

  sapp("{\"st\":{\"a\":\"%s\",\"b\":\"%s\",\"dots\":[", stateNames[activeState], stateNames[baseState]);
  bool first = true;
  for (auto& d : sessionDots::_slots) {
    if (d.state == sessionDots::EMPTY) continue;
    sapp("%s\"%s\"", first ? "" : ",",
         d.state == sessionDots::RUNNING ? "run" : d.state == sessionDots::WAITING ? "wait" : "exp");
    first = false;
  }
  sapp("]},\"s\":{\"tot\":%u,\"run\":%u,\"wait\":%u,\"done\":%s,\"tok\":%lu,\"age\":%lu,\"conn\":%s,\"via\":\"",
       tama.sessionsTotal, tama.sessionsRunning, tama.sessionsWaiting,
       tama.recentlyCompleted ? "true" : "false", (unsigned long)tama.tokensToday,
       (unsigned long)((millis() - tama.lastUpdated) / 1000),
       dataConnected() ? "true" : "false");
  sesc(dataScenarioName()); sapp("\",\"msg\":\""); sesc(tama.msg); sapp("\"}");

  if (tama.promptId[0]) {
    sapp(",\"p\":{\"id\":\""); sesc(tama.promptId);
    sapp("\",\"tool\":\"");    sesc(tama.promptTool);
    sapp("\",\"hint\":\"");    sesc(tama.promptHint);
    sapp("\",\"w\":%lu,\"sent\":%s}", (unsigned long)((millis() - promptArrivedMs) / 1000),
         responseSent ? "true" : "false");
  }

  sapp(",\"g\":%u", tama.lineGen);
  if (reqG != (int)tama.lineGen) {
    size_t mark = s_sn;
    sapp(",\"lines\":[");
    for (int i = (int)tama.nLines - 1; i >= 0; i--) {   // newest first
      sapp("%s\"", i == (int)tama.nLines - 1 ? "" : ","); sesc(tama.lines[i]); sapp("\"");
    }
    sapp("]");
    if (s_sovf) { s_sovf = false; s_sn = mark; }       // drop "lines" rather than emit broken JSON
  }

  sapp(",\"pet\":{\"lv\":%u,\"tok\":%lu,\"appr\":%u,\"deny\":%u,\"nap\":%lu,\"mood\":%u,\"fed\":%u,\"en\":%u,\"vel\":[",
       stats().level, (unsigned long)stats().tokens, stats().approvals, stats().denials,
       (unsigned long)stats().napSeconds, statsMoodTier(), statsFedProgress(), statsEnergyTier());
  for (int i = 0; i < 8; i++) sapp("%s%u", i ? "," : "", stats().velocity[i]);

  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_BT);
  sapp("]},\"dev\":{\"pct\":%d,\"mV\":%d,\"mA\":%d,\"usb\":%s,\"chg\":%s,\"heap\":%u,\"hmin\":%u,\"psram\":%u,"
       "\"up\":%lu,\"br\":%u,\"tC\":%d,\"ble\":\"%s\",\"bt\":\"",
       hb.pct, hb.mV, hb.mA, hb.usbPresent ? "true" : "false", hb.charging ? "true" : "false",
       (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getFreePsram(),
       (unsigned long)(millis() / 1000), brightLevel, hb.tempC,
       bleConnected() ? (bleSecure() ? "enc" : "open") : "none");
  sesc(btName);
  sapp("\",\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\",\"pet\":\"", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  sesc(petName()); sapp("\",\"own\":\""); sesc(ownerName());
  sapp("\",\"spec\":\""); sesc(buddySpeciesName());
  sapp("\",\"gif\":%s}", gifAvailable ? "true" : "false");

  // One key per settingsItems[] value row (0..9), same values drawSettings shows.
  uint8_t petTotal = buddySpeciesCount() + (gifAvailable ? 1 : 0);
  sapp(",\"cfg\":{\"brightness\":%u,\"volume\":%u,\"sound\":%s,\"bluetooth\":%s,\"led\":%s,\"transcript\":%s,"
       "\"clock_rot\":%u,\"ascii_pet\":%u,\"uptime\":%s,\"rotation\":%u}",
       brightLevel, cs.volume, cs.sound ? "true" : "false", cs.bt ? "true" : "false",
       cs.led ? "true" : "false", cs.hud ? "true" : "false", cs.clockRot,
       buddyMode ? buddySpeciesIdx() + 1 : petTotal, cs.showUptime ? "true" : "false",
       cs.rotation == 0 ? 0 : cs.rotation == 2 ? 180 : 270);

  uint8_t sel = resetOpen ? resetSel : settingsOpen ? settingsSel : menuSel;
  sapp(",\"ui\":{\"mode\":%u,\"pg\":%u,\"menu\":%d,\"set\":%d,\"rst\":%d,\"sel\":%u,\"off\":%d,\"nap\":%d,\"pk\":%d}",
       displayMode, infoPage, menuOpen, settingsOpen, resetOpen, sel, screenOff, napping, blePasskey() != 0);

  uint32_t n = 0;
  if (haveB && reqB <= s_beepSeq) n = s_beepSeq - reqB;
  if (n > 8) n = 8;
  sapp(",\"b\":{\"n\":%lu,\"q\":[", (unsigned long)s_beepSeq);
  for (uint32_t i = s_beepSeq - n; i != s_beepSeq; i++)
    sapp("%s[%u,%u]", i == s_beepSeq - n ? "" : ",", s_beeps[i & 7].f, s_beeps[i & 7].d);
  sapp("]},\"x\":{\"a\":%d,\"d\":%lu,\"t\":%lu}}", xferActive(),
       (unsigned long)xferProgress(), (unsigned long)xferTotal());
}

// ---- c. Commands ----------------------------------------------------------------
static void panelAck(const char* what, bool ok) {
  char b[64];
  int len = snprintf(b, sizeof(b), "{\"ack\":\"%s\",\"ok\":%s}\n", what, ok ? "true" : "false");
  Serial.write(b, len);
  Serial.flush();   // HWCDC race: ISR can leave queued bytes with TX-empty irq off; flush re-arms it
}

// Does NOT touch _lastLiveMs: page polling must not make dataConnected() true.
bool panelCommand(JsonDocument& doc) {
  const char* cmd = doc["cmd"];
  if (!cmd || strncmp(cmd, "panel_", 6)) return false;

  if (!strcmp(cmd, "panel_state")) {
    int rg = doc["g"].is<int>() ? doc["g"].as<int>() : -1;
    bool haveB = doc["b"].is<uint32_t>();
    panelBuildState(rg, haveB, haveB ? doc["b"].as<uint32_t>() : 0);
    if (s_sovf) { panelAck("panel_state", false); return true; }
    Serial.write("{\"ack\":\"panel_state\",\"ok\":true,\"data\":");
    Serial.write(s_state, s_sn);
    Serial.write("}\n");
    Serial.flush();   // HWCDC race (see panelAck)
    return true;
  }

  if (!strcmp(cmd, "panel_btn")) {
    const char* nm = doc["btn"];
    uint8_t id = !nm ? 0 : !strcmp(nm, "pwr") ? 1 : !strcmp(nm, "key") ? 2 : !strcmp(nm, "boot") ? 3 : 0;
    bool ok = id && !s_pbBtn && !(id == 1 && (doc["hold"] | false));   // PWR hold = hwPowerOff(): never remote
    if (ok) { s_pbBtn = id; s_pbPhase = 0; s_pbHold = doc["hold"] | false; }
    panelAck("panel_btn", ok);
    return true;
  }

  if (!strcmp(cmd, "panel_set")) {
    // Rows 0..9 are plain value rows; 10 opens the reset submenu, 11 is "back".
    int idx = doc["idx"] | -1;
    bool ok = idx >= 0 && idx <= 9;
    if (ok) applySetting((uint8_t)idx);
    panelAck("panel_set", ok);
    return true;
  }

  if (!strcmp(cmd, "panel_decide")) {
    const char* id = doc["id"];
    const char* dec = doc["decision"];
    bool approve = dec && !strcmp(dec, "once");
    bool ok = id && dec && (approve || !strcmp(dec, "deny"))
              && tama.promptId[0] && !responseSent && !strcmp(id, tama.promptId);
    if (ok) respondPrompt(approve);
    panelAck("panel_decide", ok);
    return true;
  }

  if (!strcmp(cmd, "panel_reset")) {
    const char* it = doc["item"];
    int idx = !it ? -1 : !strcmp(it, "char") ? 0 : !strcmp(it, "factory") ? 1 : -1;
    panelAck("panel_reset", idx >= 0);   // ack before applyReset restarts the device
    if (idx >= 0) {
      resetConfirmIdx = (uint8_t)idx;    // pre-arm: the page already did type-to-confirm
      resetConfirmUntil = millis() + 3000;
      applyReset((uint8_t)idx);
    }
    return true;
  }

  panelAck("panel_unknown", false);   // fixed string: never echo the raw command name
  return true;
}
