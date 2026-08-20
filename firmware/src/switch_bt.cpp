#include "switch_bt.h"

#ifdef ENABLE_SWITCH_BT

#include <Arduino.h>
#include <Preferences.h>
#include "config.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"

#if !defined(CONFIG_BT_HID_DEVICE_ENABLED)
#error "Bluetooth Classic HID *device* role is not enabled in this build. Every \
prebuilt Arduino ESP32 core ships with CONFIG_BT_HID_ENABLED unset, so the \
esp_bt_hid_device_* symbols are not in libbt.a. Build the 'tbeam-bt' \
environment instead - it rebuilds ESP-IDF with the role turned on via \
sdkconfig.defaults. See the README section 'Why tbeam-bt builds ESP-IDF from \
source'."
#endif

#include "esp_hidd_api.h"

// =============================================================================
//  Do not let the Arduino core throw the Bluetooth radio away before we start
// =============================================================================
//
//  Arduino's initArduino() runs before setup() and contains, in effect:
//
//      if (!btInUse()) esp_bt_controller_mem_release(ESP_BT_MODE_BTDM);
//
//  btInUse() is a weak symbol that returns false unless the sketch links
//  BluetoothSerial. We drive the ESP-IDF Bluetooth API directly and never
//  touch BluetoothSerial, so the core concluded Bluetooth was unused and
//  released the controller's memory before setup() even ran. Every later call
//  to esp_bt_controller_init() then failed with ESP_ERR_INVALID_STATE, which
//  is a genuinely baffling error to be handed when your config is correct.
//
//  Overriding the weak symbol is the supported way to say "actually, I want
//  the radio". It must be extern "C" to match the C declaration.
//
extern "C" bool btInUse();
extern "C" bool btInUse() { return true; }

// =============================================================================
//  Pro Controller HID report descriptor
// =============================================================================
//  Byte-for-byte the descriptor a real Pro Controller publishes. The Switch
//  does compare against this, so do not "tidy" it.
// -----------------------------------------------------------------------------
static const uint8_t kProControllerDescriptor[] = {
    0x05, 0x01,                    // Usage Page (Generic Desktop)
    0x15, 0x00,                    // Logical Minimum (0)
    0x09, 0x04,                    // Usage (Joystick)
    0xA1, 0x01,                    // Collection (Application)
    0x85, 0x30,                    //   Report ID (0x30)
    0x05, 0x01,                    //   Usage Page (Generic Desktop)
    0x05, 0x09,                    //   Usage Page (Button)
    0x19, 0x01,                    //   Usage Minimum (1)
    0x29, 0x0A,                    //   Usage Maximum (10)
    0x15, 0x00, 0x25, 0x01,        //   Logical 0..1
    0x75, 0x01, 0x95, 0x0A,        //   1 bit x 10
    0x55, 0x00, 0x65, 0x00,
    0x81, 0x02,                    //   Input (Data,Var,Abs)
    0x05, 0x09,                    //   Usage Page (Button)
    0x19, 0x0B, 0x29, 0x0E,        //   Usage 11..14
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x04,
    0x81, 0x02,
    0x75, 0x01, 0x95, 0x02,
    0x81, 0x03,                    //   Input (Const) - padding
    0x0B, 0x01, 0x00, 0x01, 0x00,  //   Usage (Vendor 0x00010001)
    0xA1, 0x00,                    //   Collection (Physical)
    0x0B, 0x30, 0x00, 0x01, 0x00,  //     X
    0x0B, 0x31, 0x00, 0x01, 0x00,  //     Y
    0x0B, 0x32, 0x00, 0x01, 0x00,  //     Z
    0x0B, 0x35, 0x00, 0x01, 0x00,  //     Rz
    0x15, 0x00,
    0x27, 0xFF, 0xFF, 0x00, 0x00,  //     Logical Max 65535
    0x75, 0x10, 0x95, 0x04,        //     16 bit x 4
    0x81, 0x02,
    0xC0,                          //   End Collection
    0x0B, 0x39, 0x00, 0x01, 0x00,  //   Hat switch
    0x15, 0x00, 0x25, 0x07,
    0x35, 0x00, 0x46, 0x3B, 0x01,
    0x65, 0x14,
    0x75, 0x04, 0x95, 0x01,
    0x81, 0x02,
    0x05, 0x09,                    //   Usage Page (Button)
    0x19, 0x0F, 0x29, 0x12,        //   Usage 15..18
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x04,
    0x81, 0x02,
    0x75, 0x08, 0x95, 0x34,        //   52 bytes of padding (IMU area)
    0x81, 0x03,
    0x85, 0x21,                    //   Report ID 0x21 (subcommand replies)
    0x09, 0x01, 0x75, 0x08, 0x95, 0x3F, 0x81, 0x03,
    0x85, 0x81,                    //   Report ID 0x81
    0x09, 0x02, 0x75, 0x08, 0x95, 0x3F, 0x81, 0x03,
    0x85, 0x01,                    //   Report ID 0x01 (output: rumble+subcmd)
    0x09, 0x03, 0x75, 0x08, 0x95, 0x3F, 0x91, 0x83,
    0x85, 0x10,                    //   Report ID 0x10 (output: rumble only)
    0x09, 0x04, 0x75, 0x08, 0x95, 0x3F, 0x91, 0x83,
    0x85, 0x80,                    //   Report ID 0x80 (output)
    0x09, 0x05, 0x75, 0x08, 0x95, 0x3F, 0x91, 0x83,
    0x85, 0x82,                    //   Report ID 0x82 (output)
    0x09, 0x06, 0x75, 0x08, 0x95, 0x3F, 0x91, 0x83,
    0xC0                           // End Collection
};

// =============================================================================
//  Canned SPI flash contents
// =============================================================================
//  The console reads its stick/IMU calibration out of the controller's SPI
//  flash. These are the factory defaults from a real Pro Controller dump; the
//  sticks will centre correctly with them. Anything the console asks for that
//  is not listed here is answered with 0xFF, which every region interprets as
//  "no user data written".
// -----------------------------------------------------------------------------
struct SpiChunk { uint32_t addr; uint8_t len; const uint8_t* data; };

static const uint8_t kSpi6020[24] = {   // IMU factory calibration
    0x50, 0xFD, 0x00, 0x00, 0xC6, 0x0F, 0x0F, 0x30,
    0x61, 0x96, 0x30, 0xF3, 0xD4, 0x14, 0x54, 0x41,
    0x15, 0x54, 0xC7, 0x79, 0x9C, 0x33, 0x36, 0x63
};
static const uint8_t kSpi603D[25] = {   // stick factory calibration + colours
    0xBA, 0x15, 0x62, 0x11, 0xB8, 0x7F, 0x29, 0x06,
    0x5B, 0xFF, 0xE7, 0x7E, 0x0E, 0x36, 0x56, 0x9E,
    0x85, 0x60, 0xFF, 0x32, 0x32, 0x32, 0xFF, 0xFF,
    0xFF
};
static const uint8_t kSpi6050[13] = {   // body / button colours
    0x32, 0x32, 0x32, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};
static const uint8_t kSpi6080[24] = {   // 6-axis horizontal offsets
    0x50, 0xFD, 0x00, 0x00, 0xC6, 0x0F, 0x0F, 0x30,
    0x61, 0x96, 0x30, 0xF3, 0xD4, 0x14, 0x54, 0x41,
    0x15, 0x54, 0xC7, 0x79, 0x9C, 0x33, 0x36, 0x63
};
static const uint8_t kSpi6098[18] = {
    0x0F, 0x30, 0x61, 0x96, 0x30, 0xF3, 0xD4, 0x14,
    0x54, 0x41, 0x15, 0x54, 0xC7, 0x79, 0x9C, 0x33,
    0x36, 0x63
};

static const SpiChunk kSpiTable[] = {
    { 0x6020, sizeof(kSpi6020), kSpi6020 },
    { 0x603D, sizeof(kSpi603D), kSpi603D },
    { 0x6050, sizeof(kSpi6050), kSpi6050 },
    { 0x6080, sizeof(kSpi6080), kSpi6080 },
    { 0x6098, sizeof(kSpi6098), kSpi6098 },
};

// =============================================================================
//  Module state
// =============================================================================
namespace {

volatile bool     gAppRegistered = false;
volatile bool     gConnected     = false;
volatile bool     gHandshake     = false;   // console asked for 0x30 mode
volatile uint8_t  gPlayerLeds    = 0;
volatile uint8_t  gTimer         = 0;
bool              gDebug         = false;
bool              gImuEnabled    = false;
bool              gVibEnabled    = false;
uint8_t           gReportMode    = 0x3F;    // 0x3F until told otherwise
esp_bd_addr_t     gHost          = {0};
bool              gHaveHost      = false;
volatile bool     gConnectNow    = false;   // set from a callback, acted on in loop()
Preferences       gPrefs;
char              gStatus[24]    = "starting";
PadState          gPad;
uint32_t          gLastReport    = 0;

void dbg(const char* fmt, ...)
{
    if (!gDebug) return;
    char buf[160];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    Serial.printf("[swbt] %s\n", buf);
}

// ---- stick packing ----------------------------------------------------------
// The Pro Controller packs two 12-bit axes into three bytes. Centre is 0x800.
inline uint16_t axisTo12(int8_t v)
{
    int32_t val = 2048 + ((int32_t)v * 1800) / 100;   // ~ +-1800 counts of throw
    if (val < 0)    val = 0;
    if (val > 4095) val = 4095;
    return (uint16_t)val;
}

void packStick(uint8_t* out, int8_t x, int8_t y)
{
    uint16_t hx = axisTo12(x);
    uint16_t hy = axisTo12(y);            // +y is already "up" on the console
    out[0] = (uint8_t)(hx & 0xFF);
    out[1] = (uint8_t)(((hy << 4) & 0xF0) | ((hx >> 8) & 0x0F));
    out[2] = (uint8_t)(hy >> 4);
}

// ---- button packing ---------------------------------------------------------
// Report bytes 2..4 of a 0x30/0x21 report.
void packButtons(const PadState& s, uint8_t* b)
{
    uint8_t right = 0, shared = 0, left = 0;

    if (s.buttons & PAD_Y)  right |= 0x01;
    if (s.buttons & PAD_X)  right |= 0x02;
    if (s.buttons & PAD_B)  right |= 0x04;
    if (s.buttons & PAD_A)  right |= 0x08;
    if (s.buttons & PAD_R)  right |= 0x40;
    if (s.buttons & PAD_ZR) right |= 0x80;

    if (s.buttons & PAD_MINUS)   shared |= 0x01;
    if (s.buttons & PAD_PLUS)    shared |= 0x02;
    if (s.buttons & PAD_RSTICK)  shared |= 0x04;
    if (s.buttons & PAD_LSTICK)  shared |= 0x08;
    if (s.buttons & PAD_HOME)    shared |= 0x10;
    if (s.buttons & PAD_CAPTURE) shared |= 0x20;

    if (s.buttons & PAD_DOWN)  left |= 0x01;
    if (s.buttons & PAD_UP)    left |= 0x02;
    if (s.buttons & PAD_RIGHT) left |= 0x04;
    if (s.buttons & PAD_LEFT)  left |= 0x08;
    if (s.buttons & PAD_L)     left |= 0x40;
    if (s.buttons & PAD_ZL)    left |= 0x80;

    b[0] = right; b[1] = shared; b[2] = left;
}

// Fill the common first 12 bytes shared by report 0x30 and report 0x21.
void fillCommon(uint8_t* p, const PadState& s)
{
    p[0]  = gTimer++;
    p[1]  = 0x91;              // battery full + charging state + connection info
    packButtons(s, &p[2]);
    packStick(&p[5],  s.lx, s.ly);
    packStick(&p[8],  s.rx, s.ry);
    p[11] = 0x80;              // vibrator input report
}

bool sendInput(uint8_t reportId, const uint8_t* payload, uint16_t len)
{
    if (!gConnected) return false;
    esp_err_t e = esp_bt_hid_device_send_report(
        ESP_HIDD_REPORT_TYPE_INTRDATA, reportId, len, (uint8_t*)payload);
    return e == ESP_OK;
}

// ---- 0x21 subcommand reply --------------------------------------------------
void sendSubReply(uint8_t ack, uint8_t subcmd, const uint8_t* data, uint8_t dataLen)
{
    uint8_t buf[49] = {0};
    fillCommon(buf, gPad);
    buf[12] = ack;
    buf[13] = subcmd;
    if (data && dataLen) {
        if (dataLen > sizeof(buf) - 14) dataLen = sizeof(buf) - 14;
        memcpy(&buf[14], data, dataLen);
    }
    sendInput(0x21, buf, sizeof(buf));

    // The console re-sends some subcommands (0x21, the NFC/IR config) many
    // times a second forever. Logging every reply buries everything else and
    // costs real serial bandwidth, so repeats of the same one are collapsed.
    static uint8_t  lastSub = 0xFF;
    static uint32_t repeats = 0;
    if (subcmd == lastSub) {
        if (++repeats % 200 == 0) dbg("subcmd %02X x%lu", subcmd, (unsigned long)repeats);
        return;
    }
    lastSub = subcmd;
    repeats = 0;
    dbg("reply subcmd %02X ack %02X (%u bytes)", subcmd, ack, dataLen);
}

// ---- SPI flash emulation ----------------------------------------------------
void handleSpiRead(const uint8_t* args, uint16_t argLen)
{
    // A truncated packet here would read off the end of the HID buffer.
    if (argLen < 5) { sendSubReply(0x80, 0x10, nullptr, 0); return; }

    uint32_t addr = (uint32_t)args[0] | ((uint32_t)args[1] << 8)
                  | ((uint32_t)args[2] << 16) | ((uint32_t)args[3] << 24);
    uint8_t  len  = args[4];
    if (len > 0x1D) len = 0x1D;          // reply payload cap

    uint8_t reply[5 + 0x1D];
    memcpy(reply, args, 5);
    memset(&reply[5], 0xFF, len);        // default: "nothing programmed here"

    for (const auto& c : kSpiTable) {
        if (addr >= c.addr && addr < c.addr + c.len) {
            uint32_t off  = addr - c.addr;
            uint32_t avail = c.len - off;
            uint32_t n    = (len < avail) ? len : avail;   // Arduino min() is a
            memcpy(&reply[5], c.data + off, n);            // macro, avoid it
            break;
        }
    }
    dbg("SPI read @%04X len %u", (unsigned)addr, len);
    sendSubReply(0x90, 0x10, reply, (uint8_t)(5 + len));
}

// ---- device info ------------------------------------------------------------
void handleDeviceInfo()
{
    const uint8_t* mac = esp_bt_dev_get_address();
    uint8_t d[12] = {
        0x03, 0x48,          // firmware version 3.72
        0x03,                // controller type: 3 = Pro Controller
        0x02,                // unknown, always 0x02
        0, 0, 0, 0, 0, 0,    // MAC, big endian
        0x01,                // unknown
        0x02                 // 0x02 = colours come from SPI
    };
    if (mac) for (int i = 0; i < 6; i++) d[4 + i] = mac[i];
    sendSubReply(0x82, 0x02, d, sizeof(d));
}

// ---- the subcommand dispatcher ---------------------------------------------
void handleSubcommand(uint8_t sub, const uint8_t* args, uint16_t argLen)
{
    switch (sub) {

    case 0x00:                                   // do nothing
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    case 0x01: {                                 // manual BT pairing
        uint8_t d[1] = { 0x03 };
        sendSubReply(0x81, sub, d, 1);
        break;
    }

    case 0x02:                                   // request device info
        handleDeviceInfo();
        break;

    case 0x03:                                   // set input report mode
        gReportMode = argLen ? args[0] : 0x30;
        gHandshake  = (gReportMode == 0x30);
        dbg("input report mode -> %02X", gReportMode);
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    case 0x04: {                                 // trigger buttons elapsed time
        uint8_t d[10] = {0};
        sendSubReply(0x83, sub, d, sizeof(d));
        break;
    }

    case 0x08:                                   // shipment low power state
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    case 0x10:                                   // SPI flash read
        handleSpiRead(args, argLen);
        break;

    case 0x21: {                                 // set NFC/IR MCU config
        uint8_t d[34] = {0};
        d[0] = 0x01;
        sendSubReply(0xA0, sub, d, sizeof(d));
        break;
    }

    case 0x22:                                   // set NFC/IR MCU state
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    case 0x30:                                   // set player lights
        gPlayerLeds = argLen ? args[0] : 0;
        dbg("player LEDs -> %02X", gPlayerLeds);
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    case 0x38:                                   // set HOME light
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    case 0x40:                                   // enable IMU
        gImuEnabled = argLen && args[0];
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    case 0x41:                                   // set IMU sensitivity
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    case 0x48:                                   // enable vibration
        gVibEnabled = argLen && args[0];
        sendSubReply(0x80, sub, nullptr, 0);
        break;

    default:
        // Answering an unknown subcommand with a plain ack is far safer than
        // staying silent - silence is what makes the console give up.
        dbg("UNHANDLED subcmd %02X (%u args)", sub, argLen);
        sendSubReply(0x80, sub, nullptr, 0);
        break;
    }
}

// ---- output reports from the console ---------------------------------------
void handleOutputReport(uint8_t reportId, const uint8_t* data, uint16_t len)
{
    switch (reportId) {

    case 0x01:                       // rumble + subcommand
        if (len >= 10) handleSubcommand(data[9], &data[10], (uint16_t)(len - 10));
        break;

    case 0x10:                       // rumble only - nothing to do
        break;

    case 0x80:                       // USB-style commands; harmless over BT
        if (len >= 1) dbg("0x80 cmd %02X (ignored on BT)", data[0]);
        break;

    default:
        dbg("output report %02X len %u", reportId, len);
        break;
    }
}

// Registering the HID app has to wait until the stack reports that it has
// finished initialising. esp_bt_hid_device_init() returns immediately and the
// real completion arrives later as ESP_HIDD_INIT_EVT - calling register_app
// before that event lands fails every time.
void registerHidApp()
{
    static esp_hidd_app_param_t app;      // must outlive the call
    static esp_hidd_qos_param_t qos;

    app.name          = (char*)"Pro Controller";
    app.description   = (char*)"Wireless Gamepad";
    app.provider      = (char*)"Nintendo";
    app.subclass      = 0x08;             // gamepad
    app.desc_list     = (uint8_t*)kProControllerDescriptor;
    app.desc_list_len = sizeof(kProControllerDescriptor);

    esp_err_t err = esp_bt_hid_device_register_app(&app, &qos, &qos);
    if (err != ESP_OK) {
        Serial.printf("[swbt] register_app call failed: %s\n", esp_err_to_name(err));
        strcpy(gStatus, "reg app");
    }
}

// ---- HID device callback ----------------------------------------------------
void hidCallback(esp_hidd_cb_event_t event, esp_hidd_cb_param_t* param)
{
    switch (event) {

    case ESP_HIDD_INIT_EVT:
        if (param->init.status == ESP_HIDD_SUCCESS) {
            dbg("stack init ok - registering app");
            registerHidApp();
        } else {
            Serial.println("[swbt] stack init FAILED");
            strcpy(gStatus, "hid init");
        }
        break;

    case ESP_HIDD_REGISTER_APP_EVT:
        gAppRegistered = (param->register_app.status == ESP_HIDD_SUCCESS);
        dbg("register app %s", gAppRegistered ? "ok" : "FAILED");
        if (gAppRegistered) {
            esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
            strcpy(gStatus, "waiting sync");
        }
        break;

    case ESP_HIDD_OPEN_EVT:
        if (param->open.status == ESP_HIDD_SUCCESS) {
            gConnected = true;
            gHandshake = false;
            memcpy(gHost, param->open.bd_addr, sizeof(esp_bd_addr_t));
            gHaveHost = true;
            gPrefs.putBytes("host", gHost, sizeof(gHost));
            strcpy(gStatus, "linked");
            dbg("connected to %02X:%02X:%02X:%02X:%02X:%02X",
                gHost[0], gHost[1], gHost[2], gHost[3], gHost[4], gHost[5]);
            // Stop advertising once we have a console.
            esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
        }
        break;

    case ESP_HIDD_CLOSE_EVT:
        gConnected = false;
        gHandshake = false;
        strcpy(gStatus, "disconnected");
        dbg("connection closed");
        esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
        break;

    case ESP_HIDD_INTR_DATA_EVT:
        handleOutputReport(param->intr_data.report_id,
                           param->intr_data.data,
                           param->intr_data.len);
        break;

    case ESP_HIDD_SET_REPORT_EVT:
        handleOutputReport(param->set_report.report_id,
                           param->set_report.data,
                           param->set_report.len);
        break;

    case ESP_HIDD_GET_REPORT_EVT: {
        uint8_t buf[49] = {0};
        fillCommon(buf, gPad);
        esp_bt_hid_device_send_report(ESP_HIDD_REPORT_TYPE_FEATURE,
                                      param->get_report.report_id,
                                      sizeof(buf), buf);
        break;
    }

    case ESP_HIDD_VC_UNPLUG_EVT:
        gConnected = false;
        gHandshake = false;
        strcpy(gStatus, "unplugged");
        break;

    default:
        break;
    }
}

void gapCallback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t* param)
{
    switch (event) {
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
            const uint8_t* a = param->auth_cmpl.bda;
            Serial.printf("[swbt] auth ok: %02X:%02X:%02X:%02X:%02X:%02X \"%s\"\n",
                          a[0], a[1], a[2], a[3], a[4], a[5],
                          (const char*)param->auth_cmpl.device_name);

            // A real Pro Controller opens the HID channels itself rather than
            // waiting to be called. The console here goes straight for the
            // interrupt channel without a control channel, which the stack has
            // to reject - so once a host has authenticated, we take the lead
            // and connect outbound, which brings CTRL up before INTR.
            memcpy(gHost, a, sizeof(esp_bd_addr_t));
            gHaveHost   = true;
            gConnectNow = true;
            gPrefs.putBytes("host", gHost, sizeof(gHost));
        } else {
            Serial.printf("[swbt] auth FAILED (stat %d)\n", (int)param->auth_cmpl.stat);
        }
        break;
    case ESP_BT_GAP_PIN_REQ_EVT: {
        // The Switch never asks, but some hosts do. "0000" keeps them happy.
        esp_bt_pin_code_t pin = { '0', '0', '0', '0' };
        esp_bt_gap_pin_reply(param->pin_req.bda, true, 4, pin);
        break;
    }
    default:
        break;
    }
}

} // anonymous namespace


// =============================================================================
//  Public interface
// =============================================================================
bool SwitchProBT::begin()
{
    gPrefs.begin("swremote", false);

    // Free the BLE half of the controller - we only need Classic. This is a
    // one-way door: it can only be done once, and only from the IDLE state, so
    // a second begin() after end() must not repeat it.
    static bool bleReleased = false;
    if (!bleReleased &&
        esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE) {
        esp_err_t e = esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
        Serial.printf("[swbt] release BLE memory: %s\n", esp_err_to_name(e));
        bleReleased = true;
    }

    // Bring the stack up one call at a time and say which one failed. Folding
    // these into a single boolean made a real failure completely opaque.
    esp_err_t err;

    Serial.printf("[swbt] starting: controller status %d, heap %u\n",
                  (int)esp_bt_controller_get_status(), (unsigned)ESP.getFreeHeap());

    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE) {
        esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
        cfg.mode = ESP_BT_MODE_CLASSIC_BT;
        err = esp_bt_controller_init(&cfg);
        if (err != ESP_OK) {
            Serial.printf("[swbt] controller_init failed: %s\n", esp_err_to_name(err));
            strcpy(gStatus, "ctrl init");
            return false;
        }
    }

    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED) {
        err = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT);
        if (err != ESP_OK) {
            Serial.printf("[swbt] controller_enable failed: %s\n", esp_err_to_name(err));
            strcpy(gStatus, "ctrl enable");
            return false;
        }
    }

    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_UNINITIALIZED) {
        err = esp_bluedroid_init();
        if (err != ESP_OK) {
            Serial.printf("[swbt] bluedroid_init failed: %s\n", esp_err_to_name(err));
            strcpy(gStatus, "bd init");
            return false;
        }
    }

    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_INITIALIZED) {
        err = esp_bluedroid_enable();
        if (err != ESP_OK) {
            Serial.printf("[swbt] bluedroid_enable failed: %s\n", esp_err_to_name(err));
            strcpy(gStatus, "bd enable");
            return false;
        }
    }
    Serial.println("[swbt] controller + bluedroid up");

    // The console identifies a Pro Controller partly by its name and its class
    // of device (0x002508: peripheral / gamepad). Both must be right.
    // (esp_bt_gap_set_device_name is the IDF 5 spelling; IDF 4.4 has this one.)
    esp_bt_dev_set_device_name("Pro Controller");
    {
        esp_bt_cod_t cod = {};
        cod.major   = ESP_BT_COD_MAJOR_DEV_PERIPHERAL;
        cod.minor   = 0x02;      // gamepad
        cod.service = 0x001;     // limited discoverable
        esp_bt_gap_set_cod(cod, ESP_BT_SET_COD_ALL);
    }
    {
        esp_bt_io_cap_t io = ESP_BT_IO_CAP_NONE;
        esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &io, sizeof(io));
    }

    err = esp_bt_gap_register_callback(gapCallback);
    if (err != ESP_OK) Serial.printf("[swbt] gap_register_callback: %s\n", esp_err_to_name(err));

    err = esp_bt_hid_device_register_callback(hidCallback);
    if (err != ESP_OK) Serial.printf("[swbt] hid_register_callback: %s\n", esp_err_to_name(err));

    // This kicks off initialisation; ESP_HIDD_INIT_EVT arrives later and the
    // callback registers the app from there.
    err = esp_bt_hid_device_init();
    if (err != ESP_OK) {
        Serial.printf("[swbt] hid_device_init failed: %s\n", esp_err_to_name(err));
        strcpy(gStatus, "hid init");
        return false;
    }

    // If we already know a console, walk straight up to it instead of waiting
    // for the user to open Change Grip/Order again.
    // Note the connect attempt itself is left to loop(), which waits for the
    // app registration to complete first - same asynchronous trap as above.
    if (gPrefs.getBytesLength("host") == sizeof(esp_bd_addr_t)) {
        gPrefs.getBytes("host", gHost, sizeof(gHost));
        gHaveHost = true;
        strcpy(gStatus, "reconnecting");
        dbg("known console stored, will reconnect once registered");
    } else {
        strcpy(gStatus, "sync me");
    }

    Serial.println("[swbt] Bluetooth up, pretending to be a Pro Controller");
    return true;
}

void SwitchProBT::end()
{
    if (gConnected) esp_bt_hid_device_disconnect();
    esp_bt_hid_device_deinit();
    esp_bluedroid_disable();
    esp_bluedroid_deinit();
    esp_bt_controller_disable();
    esp_bt_controller_deinit();
    gConnected = gHandshake = gAppRegistered = false;
    strcpy(gStatus, "off");
    gPrefs.end();
}

void SwitchProBT::loop()
{
    // Retry an outgoing connection every few seconds while we have a known
    // console but no link. Harmless when the console is switched off.
    static uint32_t lastTry = 0;
    if (!gConnected && gHaveHost && gAppRegistered) {
        uint32_t now = millis();
        // Connect promptly after an authentication, then keep retrying slowly.
        // Doing it here rather than inside the GAP callback keeps stack calls
        // off the Bluedroid event task.
        if (gConnectNow || now - lastTry > 3000) {
            gConnectNow = false;
            lastTry     = now;
            esp_err_t e = esp_bt_hid_device_connect(gHost);
            dbg("outbound connect: %s", esp_err_to_name(e));
        }
    }
}

bool SwitchProBT::isConnected()   { return gConnected; }
bool SwitchProBT::handshakeDone() const { return gHandshake; }
void SwitchProBT::setDebug(bool on)     { gDebug = on; }

void SwitchProBT::unpair()
{
    gPrefs.remove("host");
    gHaveHost = false;
    memset(gHost, 0, sizeof(gHost));
    if (gConnected) esp_bt_hid_device_disconnect();
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
    strcpy(gStatus, "sync me");
}

void SwitchProBT::send(const PadState& s)
{
    gPad = s;
    if (!gConnected) return;

    // The console expects a steady stream whether or not anything changed;
    // going quiet reads as a dropped controller.
    uint32_t now = millis();
    if (now - gLastReport < REPORT_INTERVAL_MS) return;
    gLastReport = now;

    uint8_t buf[49] = {0};
    fillCommon(buf, s);
    // bytes 12..47 are the IMU block; all zeroes reads as "sitting still",
    // which is exactly what we want.
    sendInput(0x30, buf, sizeof(buf));
}

const char* SwitchProBT::statusText()
{
    if (gConnected && gHandshake) return "player";
    return gStatus;
}

#endif // ENABLE_SWITCH_BT
