#pragma once
#include <stdint.h>

struct HwBattery {
  int   mV;          // battery voltage, millivolts
  int   mA;          // + discharging, − charging
  int   pct;         // 0..100, typical Li-ion curve of mV (battery_curve.h)
  bool  usbPresent;  // VBUS > 4V
  bool  charging;
  int   tempC;
};

bool hwPowerInit();
HwBattery hwBattery();
void hwPowerOff();

#include <XPowersLib.h>
XPowersPMU* hwPmuRef();   // raw access for direct register / rail control
