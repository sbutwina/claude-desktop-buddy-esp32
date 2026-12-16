#include "hw/power.h"
#include "hw/pins.h"
#include "hw/battery_curve.h"
#include <Wire.h>
#include <XPowersLib.h>

static XPowersPMU s_pmu;

bool hwPowerInit() {
  if (!s_pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, PIN_I2C_SDA, PIN_I2C_SCL)) {
    Serial.println("hwPower: AXP2101 begin failed");
    return false;
  }
  s_pmu.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V2);
  s_pmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_500MA);
  s_pmu.enableBattDetection();
  s_pmu.enableVbusVoltageMeasure();
  s_pmu.enableBattVoltageMeasure();
  s_pmu.enableTemperatureMeasure();

  // ALDO3 → display rail. enableALDO3() is idempotent.
  // DSI_PWR_EN is on VCC3V3 (R17 pull-up), so no aux LDO setup is needed.
  s_pmu.enableALDO3();

  // Configure AXP to power off on 4 s PWRON-hold (the PWR key is the only
  // software-configurable shutdown path on this board).
  // 0x22 reg: PWRON > OFFLEVEL as POWEROFF source. 0x27 reg: 4s timing.
  s_pmu.writeRegister(0x22, 0b110);
  s_pmu.writeRegister(0x27, 0x10);

  s_pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
  s_pmu.clearIrqStatus();
  return true;
}

#ifdef BATT_FAKE
// -DBATT_FAKE: replace the battery reading with a looping voltage script
// (15 s per step) that walks through ok -> low -> critical -> hysteresis ->
// clear, and pretend USB is unplugged. See README "Debugging".
static const int FAKE_MV[] = { 4000, 3800, 3720, 3680, 3700, 3715, 3745, 3770 };
static const int FAKE_STEPS = sizeof(FAKE_MV) / sizeof(FAKE_MV[0]);
#endif

HwBattery hwBattery() {
  HwBattery b;
  b.mV         = s_pmu.getBattVoltage();
#ifdef BATT_FAKE
  int fakeStep = (millis() / 15000) % FAKE_STEPS;
  b.mV = FAKE_MV[fakeStep];
#endif
  // AXP2101 (via XPowersLib) does not expose actual battery current,
  // only set charge target. We report 0 mA — info screen shows ±/charging
  // state via hb.charging instead. mA stays in struct for ABI compat.
  b.mA         = 0;
  b.pct        = battMvToPct(b.mV);
  int vbus_mV  = s_pmu.getVbusVoltage();
  b.usbPresent = vbus_mV > 4000;
  b.charging   = s_pmu.isCharging();
  b.tempC      = (int)s_pmu.getTemperature();
#ifdef BATT_FAKE
  b.usbPresent = false;
  b.charging   = false;
  static int lastStep = -1;
  if (fakeStep != lastStep) {
    lastStep = fakeStep;
    Serial.printf("[%8lu] BATT fake step %d/%d: %d mV -> %d%%\n",
                  (unsigned long)millis(), fakeStep + 1, FAKE_STEPS, b.mV, b.pct);
  }
#endif
  return b;
}

void hwPowerOff() { s_pmu.shutdown(); }

XPowersPMU* hwPmuRef() { return &s_pmu; }
