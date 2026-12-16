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

// "Mute device": a panel_state with mute:true silences hwBeep for 5 s (the page
// re-sends it every poll). It lapses by itself so a closed page can't leave the
// device silent. Beeps are still recorded in the ring for the browser to play.
static bool     s_muteOn = false;
static uint32_t s_muteAt = 0;
static bool panelMuted() { return s_muteOn && (uint32_t)(millis() - s_muteAt) < 5000; }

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
static char   s_state[4096];   // +512 pets list, +~700 cues on full state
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
  sapp(",\"cfg\":{\"brightness\":%u,\"volume\":%u,\"sound\":%s,\"bluetooth\":%s,\"led\":%s,\"transcript\":%s,"
       "\"clock_rot\":%u,\"pet\":%d,\"uptime\":%s,\"rotation\":%u}",
       brightLevel, cs.volume, cs.sound ? "true" : "false", cs.bt ? "true" : "false",
       cs.led ? "true" : "false", cs.hud ? "true" : "false", cs.clockRot,
       petVal(), cs.showUptime ? "true" : "false",
       cs.rotation == 0 ? 0 : cs.rotation == 2 ? 180 : 270);

  if (reqG < 0) {   // full state only: species names for the page's dropdown
    sapp(",\"pets\":[");
    for (uint8_t i = 0; i < buddySpeciesCount(); i++) { sapp("%s\"", i ? "," : ""); sesc(buddySpeciesNameAt(i)); sapp("\""); }
    sapp("]");
  }

  if (reqG < 0) {   // full state only: the cue table (def = equals the compiled-in default)
    sapp(",\"cues\":[");
    for (uint8_t i = 0; i < CUE_N; i++) {
      sapp("%s{\"n\":\"%s\",\"t\":[", i ? "," : "", CUE_NAMES[i]);
      for (int k = 0; k < 3 && _cues[i].t[k].f; k++) sapp("%s[%u,%u]", k ? "," : "", _cues[i].t[k].f, _cues[i].t[k].d);
      sapp("],\"def\":%s}", cueIsDefault(i) ? "true" : "false");
    }
    sapp("]");
  }

  uint8_t sel = resetOpen ? resetSel : settingsOpen ? settingsSel : menuSel;
  sapp(",\"ui\":{\"mode\":%u,\"pg\":%u,\"menu\":%d,\"set\":%d,\"rst\":%d,\"sel\":%u,\"off\":%d,\"nap\":%d,\"pk\":%d}",
       displayMode, infoPage, menuOpen, settingsOpen, resetOpen, sel, screenOff, napping, blePasskey() != 0);

  uint32_t n = 0;
  if (haveB && reqB <= s_beepSeq) n = s_beepSeq - reqB;
  if (n > 8) n = 8;
  sapp(",\"b\":{\"n\":%lu,\"mute\":%s,\"q\":[", (unsigned long)s_beepSeq, panelMuted() ? "true" : "false");
  for (uint32_t i = s_beepSeq - n; i != s_beepSeq; i++)
    sapp("%s[%u,%u]", i == s_beepSeq - n ? "" : ",", s_beeps[i & 7].f, s_beeps[i & 7].d);
  sapp("]},\"x\":{\"a\":%d,\"d\":%lu,\"t\":%lu}}", xferActive(),
       (unsigned long)xferProgress(), (unsigned long)xferTotal());
}

// ---- e. Backup / restore ------------------------------------------------------
// Shape (v:1, "cues" optional on restore): {"v":1,"stats":{nap,appr,deny,vel[8],vidx,vcnt,lvl,tok},
//  "cfg":{sound,bt,led,hud,clockRot,uptime,rot(0|180|270),vol},"pet":"..","own":"..","species":n|-1,
//  "cues":[[[f,d],..]x8]}  (cues optional on restore)
// Brightness is not persisted on this device, so it is not part of a backup.
static char   s_bk[1024];
static size_t s_bn;
static bool   s_bovf;
static void bapp(const char* fmt, ...) {
  if (s_bovf) return;
  va_list a; va_start(a, fmt);
  int k = vsnprintf(s_bk + s_bn, sizeof(s_bk) - s_bn, fmt, a);
  va_end(a);
  if (k < 0 || (size_t)k >= sizeof(s_bk) - s_bn) s_bovf = true; else s_bn += (size_t)k;
}
static void besc(const char* s) { if (!s_bovf) s_bn += jsonEsc(s_bk + s_bn, sizeof(s_bk) - s_bn, s); }

static void panelBuildBackup() {
  s_bn = 0; s_bovf = false;
  const Stats& st = _stats; Settings& cs = settings();
  bapp("{\"v\":1,\"stats\":{\"nap\":%lu,\"appr\":%u,\"deny\":%u,\"vel\":[",
       (unsigned long)st.napSeconds, st.approvals, st.denials);
  for (int i = 0; i < 8; i++) bapp("%s%u", i ? "," : "", st.velocity[i]);
  bapp("],\"vidx\":%u,\"vcnt\":%u,\"lvl\":%u,\"tok\":%lu},", st.velIdx, st.velCount, st.level, (unsigned long)st.tokens);
  bapp("\"cfg\":{\"sound\":%s,\"bt\":%s,\"led\":%s,\"hud\":%s,\"clockRot\":%u,\"uptime\":%s,\"rot\":%u,\"vol\":%u},\"pet\":\"",
       cs.sound ? "true" : "false", cs.bt ? "true" : "false", cs.led ? "true" : "false", cs.hud ? "true" : "false",
       cs.clockRot, cs.showUptime ? "true" : "false", cs.rotation == 0 ? 0 : cs.rotation == 2 ? 180 : 270, cs.volume);
  besc(petName()); bapp("\",\"own\":\""); besc(ownerName());
  bapp("\",\"species\":%d,\"cues\":[", petVal());
  for (int i = 0; i < CUE_N; i++) {
    bapp("%s[", i ? "," : "");
    for (int k = 0; k < 3 && _cues[i].t[k].f; k++) bapp("%s[%u,%u]", k ? "," : "", _cues[i].t[k].f, _cues[i].t[k].d);
    bapp("]");
  }
  bapp("]}");
}

static bool bkU(JsonVariantConst v, uint32_t mx) { return v.is<uint32_t>() && v.as<uint32_t>() <= mx; }
static bool bkS(JsonVariantConst v, size_t cap) { return v.is<const char*>() && strlen(v.as<const char*>()) < cap; }

// A cue as sent by the page / stored in a backup: [[f,d],...] with 1..3 tones, all in range.
static bool cueParse(JsonVariantConst v, Cue& out) {
  if (!v.is<JsonArrayConst>() || v.size() < 1 || v.size() > 3) return false;
  out = Cue{};
  for (size_t k = 0; k < v.size(); k++) {
    JsonVariantConst t = v[k];
    if (!t.is<JsonArrayConst>() || t.size() != 2 || !bkU(t[0], 65535) || !bkU(t[1], 65535)) return false;
    out.t[k] = { (uint16_t)t[0].as<uint32_t>(), (uint16_t)t[1].as<uint32_t>() };
  }
  return cueValid(out);
}

// Checks EVERYTHING; the caller writes nothing unless this returns true.
static bool panelRestoreValid(JsonVariantConst d) {
  if (!d.is<JsonObjectConst>() || !d["v"].is<int>() || d["v"].as<int>() != 1) return false;
  JsonVariantConst s = d["stats"], c = d["cfg"], vel = s["vel"];
  if (!bkU(s["nap"], 0xFFFFFFFFu) || !bkU(s["appr"], 65535) || !bkU(s["deny"], 65535) || !bkU(s["vidx"], 7)
      || !bkU(s["vcnt"], 8) || !bkU(s["lvl"], 255) || !bkU(s["tok"], 0xFFFFFFFFu)) return false;
  if (!vel.is<JsonArrayConst>() || vel.size() != 8) return false;
  for (int i = 0; i < 8; i++) if (!bkU(vel[i], 65535)) return false;
  if (!c["sound"].is<bool>() || !c["bt"].is<bool>() || !c["led"].is<bool>() || !c["hud"].is<bool>()
      || !c["uptime"].is<bool>() || !bkU(c["clockRot"], 2) || !bkU(c["vol"], 100)) return false;
  if (!c["rot"].is<int>() || (c["rot"].as<int>() != 0 && c["rot"].as<int>() != 180 && c["rot"].as<int>() != 270)) return false;
  if (!bkS(d["pet"], sizeof(_petName)) || !bkS(d["own"], sizeof(_ownerName))) return false;
  if (!d["species"].is<int>() || !petValid(d["species"].as<int>())) return false;
  if (!d["cues"].isNull()) {   // optional (older backups): present means all 8 must be valid
    JsonVariantConst cq = d["cues"]; Cue tmp;
    if (!cq.is<JsonArrayConst>() || cq.size() != CUE_N) return false;
    for (int i = 0; i < CUE_N; i++) if (!cueParse(cq[i], tmp)) return false;
  }
  return true;
}

static void panelRestoreApply(JsonVariantConst d) {
  JsonVariantConst s = d["stats"], c = d["cfg"];
  _stats.napSeconds = s["nap"]; _stats.approvals = s["appr"]; _stats.denials = s["deny"];
  for (int i = 0; i < 8; i++) _stats.velocity[i] = s["vel"][i];
  _stats.velIdx = s["vidx"]; _stats.velCount = s["vcnt"]; _stats.level = s["lvl"]; _stats.tokens = s["tok"];
  _dirty = true; statsSave();
  Settings& cs = settings();
  cs.sound = c["sound"]; cs.bt = c["bt"]; cs.led = c["led"]; cs.hud = c["hud"]; cs.clockRot = c["clockRot"];
  cs.showUptime = c["uptime"]; cs.volume = c["vol"];
  int rot = c["rot"]; cs.rotation = rot == 0 ? 0 : rot == 180 ? 2 : 3;
  settingsSave();
  hwAudioSetVolume(cs.volume); hwDisplaySetRotation(cs.rotation);
  petNameSet(d["pet"]); ownerSet(d["own"]);
  setPet(d["species"]);   // also persists the species key
  if (!d["cues"].isNull()) {
    for (int i = 0; i < CUE_N; i++) cueParse(d["cues"][i], _cues[i]);   // already validated
    cuesSave();
  }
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
    if (doc["mute"].is<bool>()) { s_muteOn = doc["mute"]; s_muteAt = millis(); }
    panelBuildState(rg, haveB, haveB ? doc["b"].as<uint32_t>() : 0);
    if (s_sovf) { panelAck("panel_state", false); return true; }
    Serial.write("{\"ack\":\"panel_state\",\"ok\":true,\"data\":");
    Serial.write(s_state, s_sn);
    Serial.write("}\n");
    Serial.flush();   // HWCDC race (see panelAck)
    return true;
  }

  if (!strcmp(cmd, "panel_backup")) {
    panelBuildBackup();
    if (s_bovf) { panelAck("panel_backup", false); return true; }
    Serial.write("{\"ack\":\"panel_backup\",\"ok\":true,\"data\":");
    Serial.write(s_bk, s_bn);
    Serial.write("}\n");
    Serial.flush();
    return true;
  }

  if (!strcmp(cmd, "panel_restore")) {
    bool ok = panelRestoreValid(doc["data"]);
    if (ok) panelRestoreApply(doc["data"]);
    panelAck("panel_restore", ok);
    return true;
  }

  if (!strcmp(cmd, "panel_cue")) {
    int i = doc["i"].is<int>() ? doc["i"].as<int>() : -1;
    bool ok = i >= 0 && i < CUE_N;
    Cue c;
    if (ok && (doc["reset"] | false)) c = CUE_DEF[i];
    else if (ok) ok = cueParse(doc["t"], c);
    if (ok) { _cues[i] = c; cuesSave(); }
    panelAck("panel_cue", ok);
    return true;
  }

  if (!strcmp(cmd, "panel_btn")) {
    const char* nm = doc["btn"];
    uint8_t id = !nm ? 0 : !strcmp(nm, "pwr") ? 1 : !strcmp(nm, "key") ? 2 : !strcmp(nm, "boot") ? 3 : 0;
    bool ok = id && !s_pbBtn && !(id == 1 && (doc["hold"] | false));   // PWR hold = hwPowerOff(): never remote
    if (id >= 2 && tama.promptId[0] && !responseSent) ok = false;      // KEY/BOOT answer a pending prompt: remotely only via panel_decide (checks the id)
    if (ok) { s_pbBtn = id; s_pbPhase = 0; s_pbHold = doc["hold"] | false; }
    panelAck("panel_btn", ok);
    return true;
  }

  if (!strcmp(cmd, "panel_set")) {
    // Rows 0..9 are plain value rows; 10 opens the reset submenu, 11 is "back".
    // With "val": set that row directly (bool rows take true/false, others an int;
    // see applySettingVal). Without: cycle as the on-device row does.
    int idx = doc["idx"] | -1;
    bool ok = idx >= 0 && idx <= 9;
    if (ok && !doc["val"].isNull()) {
      bool isBoolRow = idx == 2 || idx == 3 || idx == 4 || idx == 5 || idx == 8;
      JsonVariant v = doc["val"];
      ok = isBoolRow ? v.is<bool>() : (v.is<int>() && !v.is<bool>());
      if (ok) ok = applySettingVal((uint8_t)idx, isBoolRow ? (int)v.as<bool>() : v.as<int>());
    } else if (ok) applySetting((uint8_t)idx);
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
