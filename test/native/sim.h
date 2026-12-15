// Virtual-device control surface for the host test harness.
// The firmware (src/main.cpp etc.) runs unmodified against fake hw/* (fake_hw.cpp);
// tests press keys, advance a fake clock, feed JSON, and read back screens.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

void setup();   // firmware entry points (main.cpp)
void loop();

namespace sim {
enum Key { PWR = 0, KEY = 1, BOOT = 2 };

// -- time & input ------------------------------------------------------------
void boot();                              // run setup()
void step(uint32_t ms);                   // run loop() until the fake clock advances ms
void setKey(Key k, bool down);            // raw (logical) key state, sampled by hwInputUpdate
void tap(Key k, uint32_t holdMs = 80);    // press, step, release, step
void setTouch(bool down, int x = 92, int y = 112);   // raw finger state, sampled by hwInputUpdate
void tapScreen(uint32_t holdMs = 80);     // finger down, step, up, step
void hold(Key k, uint32_t ms);            // press, step ms, release, step
void serialIn(const char* jsonLine);      // as if the desktop bridge wrote a line over USB
void seedUChar(const char* ns, const char* key, uint8_t v);  // preload NVS before boot()

// -- observation ---------------------------------------------------------------
void shot(const char* name);              // last pushed frame -> out/<name>.png (3x)
extern std::string bleOut;                // bytes the device sent (permission replies etc.)
extern std::vector<uint16_t> beeps;       // every hwBeep frequency, in order
extern uint8_t rotation;                  // last hwDisplaySetRotation
void setBattery(int mV, bool usb, bool charging = false);  // fake PMU; real battMvToPct gives pct
extern bool usbPresent;                   // hwBattery().usbPresent (default true)
extern bool panelOff;                     // last hwDisplaySleep
extern bool powerOffCalled;
extern bool borderAlert;                  // red attention flash currently requested
extern uint32_t frames;                   // hwDisplayPush count
}  // namespace sim
