// =============================================================================
//  Switch Remote Programmer  -  LilyGO TTGO T-Beam
// =============================================================================
//
//  Controls (one button does everything, because the T-Beam only has one):
//
//      tap          next program slot
//      hold ~0.7s   run / stop the selected program
//      double tap   switch radio mode:  EDIT (wifi editor) <-> PLAY (bluetooth)
//      power key    same as double tap
//
//  In EDIT mode: join wifi "SwitchRemote" (pass switch1234), the editor opens
//  by itself, or browse to http://192.168.4.1
//
//  In PLAY mode the board advertises as a Pro Controller. On the Switch open
//  Controllers -> Change Grip/Order and it should appear.
//
// =============================================================================
#include <Arduino.h>
#include <Preferences.h>
#include <ArduinoJson.h>

#include "config.h"
#include "board.h"
#include "ui.h"
#include "programs.h"
#include "controller.h"
#include "portal.h"

#ifdef ENABLE_SWITCH_BT
#include "switch_bt.h"
static SwitchProBT btOut;
#else
#include "ble_hid.h"
static BleHid btOut;          // BLE keyboard + mouse + gamepad
#endif

static SerialOut       serialOut;
static ControllerOut*  out = &serialOut;

static PadState        pad;
static RadioMode       radio        = RADIO_EDIT;
static int             selectedSlot = 0;
static Preferences     prefs;
static uint32_t        lastBroadcast = 0;
static bool            fsOk = false, oledOk = false;

// -----------------------------------------------------------------------------
//  status payload shared by the web editor and the websocket
// -----------------------------------------------------------------------------
static String buildStatus()
{
    JsonDocument d;
    d["ok"]       = true;
    d["product"]  = PRODUCT_NAME;      // the web editor titles itself from this
    d["host"]     = Portal::hostname();
    d["slot"]     = selectedSlot;
    d["running"]  = gVM.running();
    d["runSlot"]  = gVM.slot();
    d["pc"]       = gVM.pc();
    d["total"]    = gVM.total();
    d["percent"]  = gVM.percent();
    d["elapsed"]  = gVM.elapsed();
    d["loops"]    = gVM.loops();
    d["tracks"]   = gVM.tracks();
    d["radio"]    = radio == RADIO_EDIT ? "edit" : (radio == RADIO_PLAY ? "play" : "off");
    d["link"]     = out->isConnected();
    d["linkText"] = out->statusText();
    d["battery"]  = Board::batteryPercent();
    d["charging"] = Board::isCharging();
    d["heap"]     = (uint32_t)ESP.getFreeHeap();

    JsonArray arr = d["slots"].to<JsonArray>();
    for (int i = 0; i < MAX_SLOTS; i++) {
        JsonObject o = arr.add<JsonObject>();
        const ProgramMeta& m = Programs::meta(i);
        o["slot"] = i;
        o["used"] = m.used;
        o["name"] = m.used ? m.name : "";
    }

    String s;
    serializeJson(d, s);
    return s;
}

// -----------------------------------------------------------------------------
//  radio mode
// -----------------------------------------------------------------------------
static void setRadio(RadioMode m)
{
    if (m == radio) return;

    // Always tear the old stack down first. WiFi and Bluetooth Classic share
    // one radio and one heap, and keeping them apart is what makes both modes
    // predictable.
    if (radio == RADIO_EDIT) Portal::end();
    if (radio == RADIO_PLAY) btOut.end();

    // Anything currently held down would stay held forever otherwise.
    if (gVM.running()) { gVM.stop(); pad.reset(); out->send(pad); }

    radio = m;
    prefs.putUChar("radio", (uint8_t)m);

    if (m == RADIO_EDIT) {
        out = &serialOut;
        UI::toast("EDIT: wifi on");
        Portal::begin();
    } else {
        UI::toast("PLAY: bluetooth");
        btOut.begin();
        out = &btOut;
    }

    Serial.printf("[mode] -> %s, heap %u\n",
                  m == RADIO_EDIT ? "EDIT" : "PLAY", (unsigned)ESP.getFreeHeap());
}

static void toggleRadio()
{
    setRadio(radio == RADIO_EDIT ? RADIO_PLAY : RADIO_EDIT);
}

// -----------------------------------------------------------------------------
//  run / stop
// -----------------------------------------------------------------------------
static bool startProgram(int slot, String& err)
{
    if (gVM.running()) { gVM.stop(); pad.reset(); out->send(pad); }

    if (!Programs::meta(slot).used) { err = "slot is empty"; return false; }

    if (!gVM.start(slot, err)) return false;

    selectedSlot = slot;
    prefs.putInt("slot", slot);

    if (!out->isConnected()) {
        UI::toast("running (no console)");
    } else {
        UI::toast("running");
    }
    return true;
}

static void stopProgram()
{
    if (!gVM.running()) return;
    gVM.stop();
    pad.reset();
    out->send(pad);            // release everything immediately
    UI::toast("stopped");
}

// -----------------------------------------------------------------------------
//  buttons
// -----------------------------------------------------------------------------
// ---- the jobs a button can ask for -----------------------------------------
static void doRunStop()
{
    if (gVM.running()) {
        stopProgram();
    } else {
        String err;
        if (!startProgram(selectedSlot, err)) {
            UI::toast(err.c_str(), 2200);
            Serial.printf("[run] %s\n", err.c_str());
        }
    }
    Portal::broadcastStatus();
}

static void doNextSlot()
{
    if (gVM.running())              { UI::toast("stop it first"); return; }
    if (Programs::slotCount() == 0) { UI::toast("no programs yet"); return; }
    selectedSlot = Programs::nextUsedSlot(selectedSlot, +1);
    prefs.putInt("slot", selectedSlot);
    Portal::broadcastStatus();
}

static void doPowerOff()
{
    UI::toast("powering off", 900);
    UI::render(UiInfo{});                  // let the toast actually appear
    delay(700);
    if (gVM.running()) { gVM.stop(); pad.reset(); out->send(pad); }
    Board::powerOff();
}

static void doRestart()
{
    UI::toast("restarting", 800);
    UI::render(UiInfo{});
    delay(600);
    ESP.restart();
}

static void handleButton(Board::Btn which, Board::BtnEvent ev)
{
    static const char* kBtn[] = { "PROG", "MODE", "POWER", "PWRKEY" };
    static const char* kEv[]  = { "none", "short", "long", "double" };
    Serial.printf("[btn] %s %s\n",
                  which < 4 ? kBtn[which] : "?", ev < 4 ? kEv[ev] : "?");

    switch (which) {

    // ---- one button for the program: pick it, run it, stop it -------------
    case Board::BTN_PROG:
        if      (ev == Board::EV_SHORT) doNextSlot();
        else if (ev == Board::EV_LONG)  doRunStop();
        break;

    // ---- one button for the radio, and for power --------------------------
    case Board::BTN_MODE:
        if      (ev == Board::EV_SHORT) toggleRadio();
        else if (ev == Board::EV_LONG)  doPowerOff();   // press again to wake
        break;

    // ---- one button for power ---------------------------------------------
    // On the T-Beam this is the AXP power key: a long press cuts power inside
    // the PMU itself and cannot be intercepted, and RST is wired to the chip's
    // EN pin, so the reset is hardware too. Both already behave the way you
    // would expect, which is why the T-Beam needs nothing wired here.
    case Board::BTN_POWER:
        if      (ev == Board::EV_LONG)   doPowerOff();
        else if (ev == Board::EV_DOUBLE) doRestart();
        break;

    case Board::BTN_PWR:                    // AXP power key, short press only
        if (ev == Board::EV_SHORT) toggleRadio();
        break;

    default:
        break;
    }
}

// =============================================================================
//  setup
// =============================================================================
void setup()
{
    Serial.begin(115200);
    delay(300);
    // The factory test greps this banner, so keep the marker word "Programmer"
    // even when the product name changes.
    Serial.printf("\n\n=== %s Programmer ===\n", PRODUCT_NAME);

    // ORDER MATTERS. The PMU gates the 3.3V rail the OLED lives on, so it has
    // to be configured before anything tries to talk to the display.
    Board::beginPower();
    Board::beginLed();
    Board::setLed(false);

    oledOk = UI::begin();
    UI::splash("starting...");

    fsOk = Programs::begin();
    if (!fsOk) UI::splash("FS ERROR");

    prefs.begin("swremote", false);
    selectedSlot = prefs.getInt("slot", 0);
    if (selectedSlot < 0 || selectedSlot >= MAX_SLOTS) selectedSlot = 0;
    if (!Programs::meta(selectedSlot).used && Programs::slotCount() > 0) {
        selectedSlot = Programs::nextUsedSlot(selectedSlot, +1);
    }

    Board::beginButtons();

    serialOut.begin();

#ifdef ENABLE_SWITCH_BT
    // The Pro Controller handshake is the least proven part of this project.
    // Leave the running commentary on until it has actually paired with a
    // console a few times - the log tells you which subcommand it died on,
    // which is the only thing that matters when it fails.
    btOut.setDebug(true);
#endif

    // Come back up in whichever mode you left it in. First ever boot lands in
    // EDIT so there is a way in without reading the manual.
    RadioMode want = (RadioMode)prefs.getUChar("radio", (uint8_t)RADIO_EDIT);
    if (want != RADIO_EDIT && want != RADIO_PLAY) want = RADIO_EDIT;

    Portal::onRun      = [](int slot, String& err) { return startProgram(slot, err); };
    Portal::onStop     = []()                      { stopProgram(); };
    Portal::onSelect   = [](int slot)              { selectedSlot = slot;
                                                     prefs.putInt("slot", slot); };
    Portal::statusJson = []()                      { return buildStatus(); };

    radio = RADIO_OFF;          // force setRadio() to actually do the work
    setRadio(want);

    Serial.printf("[boot] done, heap %u bytes\n", (unsigned)ESP.getFreeHeap());
}

// =============================================================================
//  loop
// =============================================================================
void loop()
{
    // ---- input ---------------------------------------------------------------
    Board::Btn which;
    Board::BtnEvent ev;
    while ((ev = Board::pollButton(which)) != Board::EV_NONE) {
        handleButton(which, ev);
    }

    // ---- radios --------------------------------------------------------------
    Portal::loop();
    out->loop();

    // ---- program execution ---------------------------------------------------
    if (gVM.running()) {
        gVM.tick(pad);
    }

    // Send unconditionally: a real controller keeps talking whether or not
    // anything changed, and going quiet reads to the console as a dropout.
    out->send(pad);

    // ---- LED: solid while running, slow blink while waiting for a link -------
    if (gVM.running())              Board::setLed(true);
    else if (!out->isConnected())   Board::blinkLed(900);
    else                            Board::setLed(false);

    // ---- drop the access point once nobody is using it -----------------------
    //
    // Only ever do this when there is something better to switch TO. In a build
    // without Bluetooth, PLAY mode does nothing except turn the wifi off, so
    // timing out into it just makes the board vanish from the phone - and
    // because the mode is persisted, it stays vanished across a reboot.
    if (AP_IDLE_TIMEOUT_MS && radio == RADIO_EDIT && Portal::active()
        && Portal::clients() == 0 && Portal::idleMs() > AP_IDLE_TIMEOUT_MS
        && Programs::slotCount() > 0) {          // nothing to play? stay put
        Serial.println("[ap] idle timeout, switching to PLAY");
        setRadio(RADIO_PLAY);
    }

    // ---- display + status push ----------------------------------------------
    UiInfo info;
    const ProgramMeta& m = Programs::meta(selectedSlot);
    info.slot      = selectedSlot;
    info.name      = m.used ? m.name : "";
    info.slotUsed  = m.used;
    info.slotsUsed = Programs::slotCount();
    info.running   = gVM.running();
    info.percent   = gVM.percent();
    info.pc        = gVM.pc();
    info.total     = gVM.total();
    info.elapsedMs = gVM.elapsed();
    info.loops     = gVM.loops();
    info.trackCount = gVM.tracks();
    info.radio     = radio;
    info.linkUp    = out->isConnected();
    info.linkText  = out->statusText();
    info.ssid      = Portal::ssid();
    info.pass      = Portal::pass();
    info.ip        = Portal::ip();
    info.host      = Portal::hostname();
    info.clients   = Portal::clients();
    info.battery   = Board::batteryPercent();
    info.charging  = Board::isCharging();
    UI::render(info);

    uint32_t now = millis();
    if (now - lastBroadcast > 250) {
        lastBroadcast = now;
        Portal::broadcastStatus();
    }
}
