// =============================================================================
//  ui.h - 128x64 SSD1306 screens
// =============================================================================
#pragma once
#include <Arduino.h>

enum RadioMode : uint8_t {
    RADIO_OFF  = 0,
    RADIO_EDIT = 1,   // WiFi access point + web editor
    RADIO_PLAY = 2    // Bluetooth, pretending to be a controller
};

struct UiInfo {
    int         slot       = 0;
    const char* name       = "";
    bool        slotUsed   = false;
    int         slotsUsed  = 0;

    bool        running    = false;
    uint8_t     percent    = 0;
    uint16_t    pc         = 0;
    uint16_t    total      = 0;
    uint32_t    elapsedMs  = 0;
    uint32_t    loops      = 0;
    uint8_t     trackCount = 1;

    RadioMode   radio      = RADIO_OFF;
    bool        linkUp     = false;
    const char* linkText   = "";
    const char* ssid       = "";
    const char* pass       = "";
    const char* ip         = "";
    const char* host       = "";
    int         clients    = 0;

    int         battery    = -1;
    bool        charging   = false;
};

namespace UI {

bool begin();                       // returns false if no OLED answered on I2C
bool present();

void splash(const char* status);
void toast(const char* msg, uint16_t ms = 1600);

// Call often. Redraws at ~12 fps; cheap to call every loop.
void render(const UiInfo& info);

} // namespace UI
