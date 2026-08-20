#include "ble_hid.h"

#ifndef ENABLE_SWITCH_BT

#include <Arduino.h>
#include "config.h"
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLEHIDDevice.h>
#include <BLE2902.h>

// =============================================================================
//  Report descriptor: keyboard (1), mouse (2), gamepad (3)
// =============================================================================
static const uint8_t kReportMap[] = {
    // ------------------------------------------------------------- keyboard
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x06,        // Usage (Keyboard)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)
    0x05, 0x07,        //   Usage Page (Keyboard)
    0x19, 0xE0,        //   Usage Min (LeftControl)
    0x29, 0xE7,        //   Usage Max (Right GUI)
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08,
    0x81, 0x02,        //   Input (Data,Var,Abs)  - modifier byte
    0x95, 0x01, 0x75, 0x08,
    0x81, 0x03,        //   Input (Const)         - reserved byte
    0x95, 0x06, 0x75, 0x08,
    0x15, 0x00, 0x25, 0x65,
    0x05, 0x07,
    0x19, 0x00, 0x29, 0x65,
    0x81, 0x00,        //   Input (Data,Array)    - six key slots
    0xC0,              // End Collection

    // ---------------------------------------------------------------- mouse
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x02,        // Usage (Mouse)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x02,        //   Report ID (2)
    0x09, 0x01,        //   Usage (Pointer)
    0xA1, 0x00,        //   Collection (Physical)
    0x05, 0x09,        //     Usage Page (Button)
    0x19, 0x01, 0x29, 0x03,
    0x15, 0x00, 0x25, 0x01,
    0x95, 0x03, 0x75, 0x01,
    0x81, 0x02,        //     Input - 3 buttons
    0x95, 0x01, 0x75, 0x05,
    0x81, 0x03,        //     Input (Const) - padding
    0x05, 0x01,        //     Usage Page (Generic Desktop)
    0x09, 0x30,        //     Usage (X)
    0x09, 0x31,        //     Usage (Y)
    0x09, 0x38,        //     Usage (Wheel)
    0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x03,
    0x81, 0x06,        //     Input (Data,Var,Rel)
    0xC0,              //   End Collection
    0xC0,              // End Collection

    // -------------------------------------------------------------- gamepad
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x05,        // Usage (Game Pad)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x03,        //   Report ID (3)
    0x05, 0x09,        //   Usage Page (Button)
    0x19, 0x01, 0x29, 0x10,
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x10,
    0x81, 0x02,        //   Input - 16 buttons
    0x05, 0x01,        //   Usage Page (Generic Desktop)
    0x09, 0x30,        //   X
    0x09, 0x31,        //   Y
    0x09, 0x32,        //   Z
    0x09, 0x35,        //   Rz
    0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x04,
    0x81, 0x02,        //   Input - two sticks
    0xC0               // End Collection
};

namespace {

BLEHIDDevice*     gHid      = nullptr;
BLECharacteristic* gKeyIn   = nullptr;
BLECharacteristic* gMouseIn = nullptr;
BLECharacteristic* gPadIn   = nullptr;
volatile bool     gConnected = false;
bool              gStarted   = false;
PadState          gLast;
bool              gHaveLast  = false;
uint32_t          gLastSend  = 0;
char              gStatus[20] = "off";

class ServerCB : public BLEServerCallbacks {
    void onConnect(BLEServer*) override {
        gConnected = true;
        strcpy(gStatus, "linked");
        Serial.println("[ble] host connected");
    }
    void onDisconnect(BLEServer* s) override {
        gConnected = false;
        strcpy(gStatus, "waiting");
        Serial.println("[ble] host disconnected");
        s->startAdvertising();          // become findable again immediately
    }
};

inline int8_t stickTo8(int8_t v) {
    // Programs use -100..100; HID here is -127..127.
    int32_t r = ((int32_t)v * 127) / 100;
    return (int8_t)(r < -127 ? -127 : (r > 127 ? 127 : r));
}

} // namespace


// =============================================================================
bool BleHid::begin()
{
    if (gStarted) return true;

    BLEDevice::init(PRODUCT_NAME);
    BLEServer* server = BLEDevice::createServer();
    server->setCallbacks(new ServerCB());

    gHid = new BLEHIDDevice(server);
    gKeyIn   = gHid->inputReport(1);
    gMouseIn = gHid->inputReport(2);
    gPadIn   = gHid->inputReport(3);

    gHid->manufacturer()->setValue(PRODUCT_NAME);

    // Vendor 0x1209 is pid.codes, a registry that hands out product IDs to
    // open-source hardware. Using it is the honest alternative to borrowing
    // somebody else's vendor ID. Register your own PID before selling:
    // https://pid.codes
    gHid->pnp(0x02, 0x1209, 0x0001, 0x0100);
    gHid->hidInfo(0x00, 0x01);

    // "No input, no output" - pairing needs no PIN, which is what people
    // expect from a keyboard-like accessory.
    BLEDevice::setSecurityCallbacks(nullptr);
    BLESecurity* sec = new BLESecurity();
    sec->setAuthenticationMode(ESP_LE_AUTH_BOND);
    sec->setCapability(ESP_IO_CAP_NONE);
    sec->setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);

    gHid->reportMap((uint8_t*)kReportMap, sizeof(kReportMap));
    gHid->startServices();

    BLEAdvertising* adv = server->getAdvertising();
    adv->setAppearance(HID_KEYBOARD);
    adv->addServiceUUID(gHid->hidService()->getUUID());
    adv->start();
    gHid->setBatteryLevel(100);

    gStarted = true;
    strcpy(gStatus, "waiting");
    Serial.printf("[ble] advertising as \"%s\" (keyboard + mouse + gamepad)\n",
                  PRODUCT_NAME);
    return true;
}

void BleHid::end()
{
    if (!gStarted) return;
    BLEDevice::deinit(true);
    gStarted = gConnected = false;
    gHaveLast = false;
    gHid = nullptr; gKeyIn = gMouseIn = gPadIn = nullptr;
    strcpy(gStatus, "off");
    Serial.println("[ble] stopped");
}

void BleHid::loop() {}

bool BleHid::isConnected() { return gConnected; }

const char* BleHid::statusText() { return gStatus; }

void BleHid::send(const PadState& s)
{
    if (!gConnected) return;

    // Mouse deltas are events, not state: they must go out on the tick they
    // happen even if nothing else changed, or movement would be swallowed.
    const bool motion  = s.mouseDx || s.mouseDy || s.mouseWheel;
    const bool changed = !gHaveLast || !(s == gLast);
    if (!changed && !motion) return;

    uint32_t now = millis();
    if (!motion && now - gLastSend < REPORT_INTERVAL_MS) return;
    gLastSend = now;

    // ---- keyboard ----------------------------------------------------------
    if (!gHaveLast || s.mods != gLast.mods ||
        memcmp(s.keys, gLast.keys, sizeof(s.keys))) {
        uint8_t rep[8] = {0};
        rep[0] = s.mods;
        for (int i = 0; i < MAX_KEYS_HELD; i++) rep[2 + i] = s.keys[i];
        gKeyIn->setValue(rep, sizeof(rep));
        gKeyIn->notify();
    }

    // ---- mouse -------------------------------------------------------------
    if (motion || !gHaveLast || s.mouseBtns != gLast.mouseBtns) {
        uint8_t rep[4];
        rep[0] = s.mouseBtns;
        rep[1] = (uint8_t)s.mouseDx;
        rep[2] = (uint8_t)s.mouseDy;
        rep[3] = (uint8_t)s.mouseWheel;
        gMouseIn->setValue(rep, sizeof(rep));
        gMouseIn->notify();
    }

    // ---- gamepad -----------------------------------------------------------
    if (!gHaveLast || s.buttons != gLast.buttons ||
        s.lx != gLast.lx || s.ly != gLast.ly ||
        s.rx != gLast.rx || s.ry != gLast.ry) {
        uint8_t rep[6];
        uint16_t b = (uint16_t)(s.buttons & 0xFFFF);
        rep[0] = (uint8_t)(b & 0xFF);
        rep[1] = (uint8_t)(b >> 8);
        rep[2] = (uint8_t)stickTo8(s.lx);
        rep[3] = (uint8_t)stickTo8(-s.ly);   // HID Y grows downwards
        rep[4] = (uint8_t)stickTo8(s.rx);
        rep[5] = (uint8_t)stickTo8(-s.ry);
        gPadIn->setValue(rep, sizeof(rep));
        gPadIn->notify();
    }

    gLast = s;
    gHaveLast = true;
}

#endif // !ENABLE_SWITCH_BT
