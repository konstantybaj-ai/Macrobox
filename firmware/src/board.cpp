#include "board.h"
#include <Wire.h>
#include <XPowersLib.h>
#include <esp_sleep.h>

namespace Board {

// =============================================================================
//  POWER MANAGEMENT
// =============================================================================
//
//  Why this file exists at all:
//
//  On T-Beam v1.0/v1.1/v1.2 the ESP32 is NOT the only thing on the board that
//  needs switching on. The AXP192 (or AXP2101 on v1.2) gates the 3.3V rail that
//  feeds the I2C header, the LoRa module and the GPS. Out of reset, DCDC1 is
//  usually already up but LDO2/LDO3 are in an undefined state, and on plenty of
//  boards the OLED simply stays dark until you poke the PMU over I2C.
//
//  If your OLED never lights up: this is the first place to look.
//
// -----------------------------------------------------------------------------

static XPowersLibInterface* pmu       = nullptr;
static bool                 pmuIsAxp2101 = false;
static char                 pmuLabel[16] = "none";

static bool probePmu()
{
    // Try AXP2101 first (v1.2 boards), then AXP192 (v1.0/v1.1).
    pmu = new XPowersAXP2101(Wire, PIN_I2C_SDA, PIN_I2C_SCL);
    if (pmu->init()) {
        pmuIsAxp2101 = true;
        strcpy(pmuLabel, "AXP2101");
        return true;
    }
    delete pmu;

    pmu = new XPowersAXP192(Wire, PIN_I2C_SDA, PIN_I2C_SCL);
    if (pmu->init()) {
        pmuIsAxp2101 = false;
        strcpy(pmuLabel, "AXP192");
        return true;
    }
    delete pmu;
    pmu = nullptr;
    return false;
}

bool beginPower()
{
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000UL);

    if (!probePmu()) {
        Serial.println("[pmu] no AXP found - assuming T-Beam v0.7 (rails hard-wired)");
        return false;
    }
    Serial.printf("[pmu] %s detected\n", pmuLabel);

    if (pmuIsAxp2101) {
        // ---- T-Beam v1.2 rail map -------------------------------------------
        pmu->setPowerChannelVoltage(XPOWERS_DCDC1, 3300);   // main 3.3V / OLED
        pmu->enablePowerOutput(XPOWERS_DCDC1);
        pmu->setPowerChannelVoltage(XPOWERS_ALDO2, 3300);   // LoRa
        pmu->setPowerChannelVoltage(XPOWERS_ALDO3, 3300);   // GPS
    } else {
        // ---- T-Beam v1.0 / v1.1 rail map ------------------------------------
        pmu->setPowerChannelVoltage(XPOWERS_DCDC1, 3300);   // main 3.3V / OLED
        pmu->enablePowerOutput(XPOWERS_DCDC1);
        pmu->setPowerChannelVoltage(XPOWERS_LDO2, 3300);    // LoRa
        pmu->setPowerChannelVoltage(XPOWERS_LDO3, 3300);    // GPS
    }

    // We use neither the radio nor the GPS. Leaving them off is worth roughly
    // 60-90 mA, which on a 18650 is the difference between 4 h and 10 h.
    setLoRaPower(false);
    setGpsPower(false);

    // Give the OLED rail a moment to settle before anyone talks to it.
    delay(50);
    return true;
}

void setLoRaPower(bool on)
{
    if (!pmu) return;
    const uint8_t ch = pmuIsAxp2101 ? XPOWERS_ALDO2 : XPOWERS_LDO2;
    if (on) pmu->enablePowerOutput(ch);
    else    pmu->disablePowerOutput(ch);
}

void setGpsPower(bool on)
{
    if (!pmu) return;
    const uint8_t ch = pmuIsAxp2101 ? XPOWERS_ALDO3 : XPOWERS_LDO3;
    if (on) pmu->enablePowerOutput(ch);
    else    pmu->disablePowerOutput(ch);
}

bool        pmuPresent() { return pmu != nullptr; }
const char* pmuName()    { return pmuLabel; }

float batteryVolts()
{
    if (!pmu) return -1.0f;
    uint16_t mv = pmu->getBattVoltage();      // millivolts
    if (mv == 0) return -1.0f;                // no battery connected
    return mv / 1000.0f;
}

int batteryPercent()
{
    if (!pmu) return -1;

    // AXP2101 has a real fuel gauge; AXP192 does not, so we interpolate a
    // typical Li-ion discharge curve from the pack voltage.
    if (pmuIsAxp2101) {
        int p = pmu->getBatteryPercent();
        if (p >= 0) return p;
    }

    float v = batteryVolts();
    if (v < 0) return -1;

    static const float curveV[] = { 3.30f, 3.60f, 3.70f, 3.75f, 3.80f,
                                    3.85f, 3.90f, 3.95f, 4.05f, 4.20f };
    static const int   curveP[] = {     0,     8,    20,    32,    45,
                                       58,    70,    82,    92,   100 };
    if (v <= curveV[0]) return 0;
    for (size_t i = 1; i < sizeof(curveV) / sizeof(curveV[0]); i++) {
        if (v <= curveV[i]) {
            float t = (v - curveV[i - 1]) / (curveV[i] - curveV[i - 1]);
            return (int)(curveP[i - 1] + t * (curveP[i] - curveP[i - 1]) + 0.5f);
        }
    }
    return 100;
}

bool isCharging()   { return pmu ? pmu->isCharging()   : false; }
bool usbPluggedIn() { return pmu ? pmu->isVbusIn()     : false; }


// =============================================================================
//  BUTTONS
// =============================================================================
//
//  A T-Beam gives you exactly one free button, so every button has to earn its
//  keep. Each one reports short / long / double press:
//
//     USER short   -> next program slot
//     USER long    -> run / stop
//     USER double  -> toggle Edit(WiFi) <-> Play(Bluetooth)
//
//  Note on GPIO 34..39: they are input-only and have NO internal pullup. The
//  T-Beam has an external pullup on the user button, which is why pinMode()
//  below is INPUT and not INPUT_PULLUP. If you wire extra buttons, use pins
//  that do have pullups (13, 25, 32, 33) - those get INPUT_PULLUP.
//
// -----------------------------------------------------------------------------

struct BtnSlot {
    int8_t   pin;            // -1 = not a GPIO button (e.g. the PMU power key)
    bool     activeLow;
    bool     level;          // debounced logical level: true = pressed
    bool     raw;
    uint32_t rawChangeAt;
    uint32_t pressedAt;
    bool     longFired;
    bool     pendingShort;   // a short press waiting to see if it doubles
    uint32_t pendingSince;
};

static BtnSlot slots[BTN_COUNT];

// Small FIFO so a single poll() call never loses an event.
static BtnEvent evQ[8];
static Btn      evWho[8];
static uint8_t  evHead = 0, evTail = 0;

static void pushEvent(Btn b, BtnEvent e)
{
    uint8_t next = (uint8_t)((evHead + 1) % 8);
    if (next == evTail) return;      // queue full, drop (should never happen)
    evQ[evHead]   = e;
    evWho[evHead] = b;
    evHead        = next;
}

void beginButtons()
{
    for (int i = 0; i < BTN_COUNT; i++) {
        slots[i] = BtnSlot{ -1, true, false, false, 0, 0, false, false, 0 };
    }

    // Modules that drive the pin high bring their own pull-down, so asking for
    // an internal pullup as well would fight it.
    const bool activeLow = !BTN_ACTIVE_HIGH;
    const int  mode      = BTN_ACTIVE_HIGH ? INPUT : INPUT_PULLUP;

    slots[BTN_PROG].pin       = PIN_BTN_PROG;
    slots[BTN_PROG].activeLow = activeLow;
    // GPIO 34..39 on the T-Beam cannot do INPUT_PULLUP at all - the board has
    // an external one. Every other pin used here can.
    pinMode(PIN_BTN_PROG, PROG_HAS_PULLUP ? mode : INPUT);

    if (PIN_BTN_MODE >= 0) {
        slots[BTN_MODE].pin       = PIN_BTN_MODE;
        slots[BTN_MODE].activeLow = activeLow;
        pinMode(PIN_BTN_MODE, mode);
    }
    if (PIN_BTN_POWER >= 0) {
        slots[BTN_POWER].pin       = PIN_BTN_POWER;
        slots[BTN_POWER].activeLow = activeLow;
        pinMode(PIN_BTN_POWER, mode);
    }

    slots[BTN_PWR].pin = -1;                 // fed from the PMU IRQ instead

    // If a button press just woke us from deep sleep, that button is still
    // held down. Without this, releasing it would immediately register as a
    // press and switch the radio mode - so the device would appear to turn on
    // and change mode in one action.
    esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    if (cause == ESP_SLEEP_WAKEUP_EXT0 || cause == ESP_SLEEP_WAKEUP_EXT1) {
        Serial.println("[pwr] woken by button - waiting for release");
        uint32_t until = millis() + 3000;          // never block forever
        while (millis() < until) {
            bool anyHeld = false;
            for (int i = 0; i < BTN_COUNT; i++) {
                if (slots[i].pin < 0) continue;
                if (digitalRead(slots[i].pin) == (slots[i].activeLow ? LOW : HIGH))
                    anyHeld = true;
            }
            if (!anyHeld) break;
            delay(20);
        }
        delay(BTN_DEBOUNCE_MS);
    }

    // Ask the PMU to raise an IRQ on a short press of the power key so we can
    // use it as a second button. A long press is handled inside the AXP itself
    // and powers the board down - we cannot intercept that, by design.
    if (pmu && PIN_PMU_IRQ >= 0) {
        if (pmuIsAxp2101) {
            pmu->disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
            pmu->clearIrqStatus();
            pmu->enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
        } else {
            pmu->disableIRQ(XPOWERS_AXP192_ALL_IRQ);
            pmu->clearIrqStatus();
            pmu->enableIRQ(XPOWERS_AXP192_PKEY_SHORT_IRQ);
        }
        pinMode(PIN_PMU_IRQ, INPUT);
    }
}

static void serviceGpio(Btn b, uint32_t now)
{
    BtnSlot& s = slots[b];
    if (s.pin < 0) return;

    bool raw = digitalRead(s.pin) == (s.activeLow ? LOW : HIGH);

    if (raw != s.raw) {                       // edge -> restart debounce timer
        s.raw         = raw;
        s.rawChangeAt = now;
    } else if (raw != s.level && (now - s.rawChangeAt) >= BTN_DEBOUNCE_MS) {
        s.level = raw;                        // debounced transition

        if (s.level) {                        // ---- pressed
            s.pressedAt = now;
            s.longFired = false;
        } else {                              // ---- released
            if (!s.longFired) {
                if (s.pendingShort && (now - s.pendingSince) <= BTN_DOUBLE_MS) {
                    s.pendingShort = false;
                    pushEvent(b, EV_DOUBLE);
                } else {
                    s.pendingShort = true;    // hold it, might become a double
                    s.pendingSince = now;
                }
            }
        }
    }

    // Long press fires while still held down - feels much better than firing
    // on release, because you get feedback the instant the threshold is hit.
    if (s.level && !s.longFired && (now - s.pressedAt) >= BTN_LONG_MS) {
        s.longFired    = true;
        s.pendingShort = false;
        pushEvent(b, EV_LONG);
    }

    // The double-press window expired, so it really was a single short press.
    if (s.pendingShort && (now - s.pendingSince) > BTN_DOUBLE_MS) {
        s.pendingShort = false;
        pushEvent(b, EV_SHORT);
    }
}

static void servicePmuKey(uint32_t now)
{
    if (!pmu || PIN_PMU_IRQ < 0) return;
    // The IRQ pin is active low. Only bother reading registers when it asserts.
    if (digitalRead(PIN_PMU_IRQ) != LOW) return;

    pmu->getIrqStatus();
    if (pmu->isPekeyShortPressIrq()) {
        pushEvent(BTN_PWR, EV_SHORT);
    }
    pmu->clearIrqStatus();
    (void)now;
}

BtnEvent pollButton(Btn& which)
{
    uint32_t now = millis();

    serviceGpio(BTN_PROG,  now);
    serviceGpio(BTN_MODE,  now);
    serviceGpio(BTN_POWER, now);
    servicePmuKey(now);

    if (evTail == evHead) return EV_NONE;
    which        = evWho[evTail];
    BtnEvent ev  = evQ[evTail];
    evTail       = (uint8_t)((evTail + 1) % 8);
    return ev;
}


// =============================================================================
//  LED
// =============================================================================
static bool     ledState   = false;
static uint32_t ledToggled = 0;

void beginLed()
{
    pinMode(PIN_LED, OUTPUT);
    setLed(false);
}

void setLed(bool on)
{
    ledState = on;
    // T-Beam drives its LED low to light it; a plain devkit drives it high.
    digitalWrite(PIN_LED, (on ^ (bool)LED_ACTIVE_LOW) ? HIGH : LOW);
}

void blinkLed(uint16_t periodMs)
{
    uint32_t now = millis();
    if (now - ledToggled >= periodMs) {
        ledToggled = now;
        setLed(!ledState);
    }
}

void powerOff()
{
    Serial.println("[pwr] shutting down");
    Serial.flush();
    setLed(false);

    if (pmu) {
        // A real cut: the PMU drops every rail including the ESP32's own.
        // The board's own power key brings it back, whatever the GPIO buttons
        // are doing, so nothing below applies on those boards.
        pmu->shutdown();
        delay(200);
    }

    // No PMU: deep sleep instead. ~10 uA, and from the outside it is
    // indistinguishable from off.
    //
    // Which buttons can wake it depends on how they are wired, and this is a
    // limitation of the chip rather than a choice:
    //
    //   * the original ESP32 offers ext1 wake on ANY_HIGH or ALL_LOW only
    //     (ANY_LOW arrived with the S2/S3, which this project cannot use
    //     because they have no Bluetooth Classic)
    //   * ordinary switches wired to GND read LOW when pressed, and ALL_LOW
    //     would mean holding every button down at once to wake up
    //
    // So: buttons wired as modules that drive the pin HIGH get "any button
    // wakes". Plain switches to GND get the MODE button - which is the same
    // button that turned it off, so it behaves like a power switch.
#if BTN_ACTIVE_HIGH
    uint64_t mask = 0;
    if (PIN_BTN_MODE  >= 0) mask |= 1ULL << PIN_BTN_MODE;
    if (PIN_BTN_PROG  >= 0) mask |= 1ULL << PIN_BTN_PROG;
    if (PIN_BTN_POWER >= 0) mask |= 1ULL << PIN_BTN_POWER;
    esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_HIGH);
#else
    esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_MODE, 0);
#endif

    esp_deep_sleep_start();
}

} // namespace Board
