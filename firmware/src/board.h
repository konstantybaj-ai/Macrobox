// =============================================================================
//  board.h - power management (AXP192/AXP2101) + button input
// =============================================================================
#pragma once
#include <Arduino.h>
#include "config.h"

// --------------------------------------------------------------------- PMU --
namespace Board {

// Brings up I2C, detects and configures the PMU, switches on the 3.3V rail
// that feeds the OLED header. MUST be called before the display is touched.
// Returns false if no PMU was found (T-Beam v0.7 has none - that is fine,
// the rails are hard-wired on that revision).
bool beginPower();

// Turn the LoRa radio / GPS rails on or off. Both are off by default because
// this project uses neither, and killing them roughly doubles battery life.
void setLoRaPower(bool on);
void setGpsPower(bool on);

bool  pmuPresent();
const char* pmuName();

// Battery telemetry. Returns -1 when unknown (no PMU, or no battery attached).
int   batteryPercent();
float batteryVolts();
bool  isCharging();
bool  usbPluggedIn();

// ----------------------------------------------------------------- buttons --
// Logical buttons the rest of the firmware knows about.
enum Btn : uint8_t {
    BTN_PROG  = 0,   // tap: next program   hold: start / stop
    BTN_MODE  = 1,   // tap: EDIT <-> PLAY
    BTN_POWER = 2,   // hold: off           x2: restart
    BTN_PWR   = 3,   // the AXP power key, on boards that have a PMU
    BTN_COUNT = 4
};

enum BtnEvent : uint8_t {
    EV_NONE = 0,
    EV_SHORT,
    EV_LONG,
    EV_DOUBLE
};

void beginButtons();

// Call every loop(). Returns one event at a time; call it in a while-loop if
// you want to drain everything that happened this tick.
// `which` receives the button the event belongs to.
BtnEvent pollButton(Btn& which);

void beginLed();
void setLed(bool on);
void blinkLed(uint16_t periodMs);   // call repeatedly; non-blocking

// Cut power. On a board with a PMU that really is off; on a plain devkit it is
// deep sleep, which draws about 10 uA and looks the same from outside.
// A button press brings it back - see the comment in the implementation for
// which buttons can do that and why it depends on how they are wired.
void powerOff();

} // namespace Board
