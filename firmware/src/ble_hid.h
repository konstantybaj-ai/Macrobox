// =============================================================================
//  ble_hid.h - MacroBox as a Bluetooth LE keyboard + mouse + gamepad
// =============================================================================
//
//  This is the output the product ships with. It is an ordinary BLE HID
//  peripheral: Windows, macOS, Linux, Android and Steam Deck all pair with it
//  from their normal Bluetooth settings, with no driver and no vendor ID
//  belonging to anyone else.
//
//  One device advertises three reports:
//
//     ID 1  keyboard   modifiers + six simultaneous keys
//     ID 2  mouse      three buttons, relative X/Y, wheel
//     ID 3  gamepad    16 buttons + two sticks
//
//  Sending all three from one connection is why a program can hold a stick
//  while typing - the same reason the VM has parallel tracks.
//
// =============================================================================
#pragma once
#include "controller.h"

#ifndef ENABLE_SWITCH_BT      // BLE and the console build are mutually exclusive

class BleHid : public ControllerOut {
public:
    bool        begin() override;
    void        end() override;
    void        loop() override;
    bool        isConnected() override;
    void        send(const PadState& s) override;
    const char* statusText() override;
};

#endif
