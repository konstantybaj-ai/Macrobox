// =============================================================================
//  controller.h - the abstract "thing that presses buttons on a Switch"
// =============================================================================
//  Everything above this line (editor, storage, VM, display) is completely
//  independent of HOW the buttons reach the console. That matters, because the
//  Bluetooth Pro Controller emulation is the one part of this project you
//  cannot test without a real Switch in front of you. Swap in SerialOut and the
//  whole rest of the system is debuggable on a desk with nothing attached.
// =============================================================================
#pragma once
#include <Arduino.h>

// ---- logical button bits (our own ordering; mapped to the real Pro Controller
//      report layout inside switch_bt.cpp) --------------------------------------
enum : uint32_t {
    PAD_Y       = 1UL << 0,
    PAD_X       = 1UL << 1,
    PAD_B       = 1UL << 2,
    PAD_A       = 1UL << 3,
    PAD_L       = 1UL << 4,
    PAD_R       = 1UL << 5,
    PAD_ZL      = 1UL << 6,
    PAD_ZR      = 1UL << 7,
    PAD_MINUS   = 1UL << 8,
    PAD_PLUS    = 1UL << 9,
    PAD_LSTICK  = 1UL << 10,   // clicking the stick in
    PAD_RSTICK  = 1UL << 11,
    PAD_HOME    = 1UL << 12,
    PAD_CAPTURE = 1UL << 13,
    PAD_UP      = 1UL << 14,
    PAD_DOWN    = 1UL << 15,
    PAD_LEFT    = 1UL << 16,
    PAD_RIGHT   = 1UL << 17
};

// ---- keyboard modifiers (HID standard bit order) ----------------------------
enum : uint8_t {
    KMOD_CTRL  = 0x01,
    KMOD_SHIFT = 0x02,
    KMOD_ALT   = 0x04,
    KMOD_GUI   = 0x08,      // Windows / Command
};

#define MAX_KEYS_HELD 6     // what a boot-protocol HID keyboard can report

// ---- mouse buttons ----------------------------------------------------------
enum : uint8_t {
    MBTN_LEFT   = 0x01,
    MBTN_RIGHT  = 0x02,
    MBTN_MIDDLE = 0x04,
};

// One struct carries everything the device can be doing at this instant:
// gamepad, keyboard and mouse together. Any given output only looks at the
// parts it can send - the console emulation ignores keys, a BLE HID device
// sends all three.
struct PadState {
    uint32_t buttons = 0;
    int8_t   lx = 0, ly = 0;   // -100 .. +100, +y is up
    int8_t   rx = 0, ry = 0;

    uint8_t  mods = 0;                     // KMOD_*
    uint8_t  keys[MAX_KEYS_HELD] = {0};    // HID usage codes currently held

    uint8_t  mouseBtns = 0;                // MBTN_*
    int8_t   mouseDx = 0, mouseDy = 0;     // relative, consumed on send
    int8_t   mouseWheel = 0;

    void reset() {
        buttons = 0; lx = ly = rx = ry = 0;
        mods = 0; memset(keys, 0, sizeof(keys));
        mouseBtns = 0; mouseDx = mouseDy = mouseWheel = 0;
    }

    bool addKey(uint8_t usage) {
        for (int i = 0; i < MAX_KEYS_HELD; i++) if (keys[i] == usage) return true;
        for (int i = 0; i < MAX_KEYS_HELD; i++)
            if (keys[i] == 0) { keys[i] = usage; return true; }
        return false;                      // six already down, ignore
    }
    void removeKey(uint8_t usage) {
        for (int i = 0; i < MAX_KEYS_HELD; i++) if (keys[i] == usage) keys[i] = 0;
    }

    bool operator==(const PadState& o) const {
        return buttons == o.buttons && lx == o.lx && ly == o.ly
            && rx == o.rx && ry == o.ry
            && mods == o.mods && !memcmp(keys, o.keys, sizeof(keys))
            && mouseBtns == o.mouseBtns && mouseDx == o.mouseDx
            && mouseDy == o.mouseDy && mouseWheel == o.mouseWheel;
    }
};

class ControllerOut {
public:
    virtual ~ControllerOut() {}
    virtual bool        begin()        = 0;
    virtual void        end()          {}
    virtual void        loop()         {}
    virtual bool        isConnected()  = 0;
    virtual void        send(const PadState& s) = 0;
    virtual const char* statusText()   = 0;   // short string for the OLED
};

// -----------------------------------------------------------------------------
//  Desk-testing implementation: prints every state change to the serial monitor.
// -----------------------------------------------------------------------------
class SerialOut : public ControllerOut {
public:
    bool begin() override { Serial.println("[out] serial dummy controller"); return true; }
    bool isConnected() override { return true; }
    const char* statusText() override { return "Serial"; }

    void send(const PadState& s) override {
        if (s == last_) return;               // only log real changes
        last_ = s;
        Serial.printf("[pad] %06lX  L(%4d,%4d) R(%4d,%4d)\n",
                      (unsigned long)s.buttons, s.lx, s.ly, s.rx, s.ry);
    }
private:
    PadState last_;
};

// name <-> bit helpers (shared by the JSON parser and the serial logger)
uint32_t    padBitFromName(const char* name);
const char* padNameFromBit(uint32_t bit);

// Keyboard: turn a name from a program ("a", "enter", "f5", "left") into a HID
// usage code. Returns 0 when unknown.
uint8_t     keyUsageFromName(const char* name);

// Modifier name ("ctrl", "shift", "alt", "gui") -> KMOD_* bit, or 0.
uint8_t     keyModFromName(const char* name);

// A printable character -> usage code, setting `needShift` when the character
// requires it. Used to expand type("Hello") into individual key presses.
uint8_t     keyUsageFromChar(char c, bool& needShift);
