// =============================================================================
//  switch_bt.h - Nintendo Switch Pro Controller emulation over Bluetooth Classic
// =============================================================================
//
//  READ THIS FIRST
//  ---------------
//  Your T-Beam's ESP32-D0WDQ6 has no native USB peripheral - the micro-USB port
//  is wired to a CP2104 serial bridge. USB HID emulation is therefore not
//  possible on this board, full stop. The only route to the console is
//  Bluetooth Classic HID, which is exactly how a genuine Pro Controller
//  connects, so nothing is lost.
//
//  What that costs us: the Switch does not accept a generic HID gamepad. It
//  expects a device that answers Nintendo's proprietary subcommand protocol -
//  device info, SPI flash reads for stick calibration, input report mode, and
//  so on. That protocol is implemented below from the public reverse
//  engineering notes (dekuNukem/Nintendo_Switch_Reverse_Engineering).
//
//  This is the one module in the project I could not verify without a console
//  on the bench. The descriptor, the subcommand table and the report layout
//  are all faithful to the documented protocol, but expect to iterate here.
//  Turn on verbose logging (setDebug(true)) and watch which subcommand the
//  Switch stops at - that is always where the problem is.
//
// =============================================================================
#pragma once
#include "controller.h"

#ifdef ENABLE_SWITCH_BT

class SwitchProBT : public ControllerOut {
public:
    bool        begin() override;
    void        end() override;
    void        loop() override;
    bool        isConnected() override;
    void        send(const PadState& s) override;
    const char* statusText() override;

    // Forget the paired console so you can sync to a different one.
    void  unpair();
    void  setDebug(bool on);

    // True once the console has finished the handshake and started asking for
    // 0x30 input reports. Until then it is connected but not yet "a player".
    bool  handshakeDone() const;
};

#endif // ENABLE_SWITCH_BT
