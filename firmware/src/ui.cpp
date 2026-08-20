#include "ui.h"
#include "config.h"
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

namespace UI {

static Adafruit_SSD1306 oled(OLED_W, OLED_H, &Wire, OLED_RESET_PIN);
static bool     ok         = false;
static uint32_t lastDraw   = 0;
static char     toastMsg[24] = {0};
static uint32_t toastUntil = 0;

bool present() { return ok; }

bool begin()
{
    // Wire.begin() already happened in Board::beginPower() - the PMU and the
    // OLED share the bus, and the PMU has to come up first or the display has
    // no 3.3V to answer with.

    // Boards with a wired OLED reset line (Heltec) need it pulsed first. The
    // panel simply never answers otherwise, which looks exactly like a dead
    // display or wrong I2C pins.
    if (PIN_OLED_RST >= 0) {
        pinMode(PIN_OLED_RST, OUTPUT);
        digitalWrite(PIN_OLED_RST, LOW);
        delay(20);
        digitalWrite(PIN_OLED_RST, HIGH);
        delay(50);
    }

    ok = oled.begin(SSD1306_SWITCHCAPVCC, I2C_ADDR_OLED, false, false);
    if (!ok) {
        Serial.println("[oled] not found at 0x3C - check the 4-pin header and "
                       "that the PMU brought up DCDC1");
        return false;
    }
    oled.setTextColor(SSD1306_WHITE);
    oled.clearDisplay();
    oled.display();
    Serial.println("[oled] ready");
    return true;
}

void splash(const char* status)
{
    if (!ok) return;
    oled.clearDisplay();
    oled.setTextSize(1);
    oled.setCursor(0, 4);
    oled.println(PRODUCT_NAME);
    oled.drawFastHLine(0, 14, OLED_W, SSD1306_WHITE);
    oled.setCursor(0, 22);
    oled.println(status);
    oled.display();
}

void toast(const char* msg, uint16_t ms)
{
    strncpy(toastMsg, msg, sizeof(toastMsg) - 1);
    toastMsg[sizeof(toastMsg) - 1] = 0;
    toastUntil = millis() + ms;
    lastDraw   = 0;                     // force an immediate redraw
}

// -----------------------------------------------------------------------------
//  Layout budget for a 128x64 panel at text size 1
//  -------------------------------------------------------------------------
//  A character cell is 6x8 px, so exactly 21 characters fit across and the
//  lowest line you can draw fully is y=56 (56+8 = 64). Anything longer or
//  lower is silently chopped off by the driver, which is what was happening
//  to the hint line and to longer program names.
//
//    y=0    top bar
//    y=10   rule
//    y=14   line 1
//    y=24   line 2
//    y=36   line 3
//    y=45   line 4
//    y=54   rule
//    y=56   footer  (last row that fits)
// -----------------------------------------------------------------------------
#define OLED_COLS   21
#define ROW_TOP      0
#define ROW_1       14
#define ROW_2       24
#define ROW_3       36
#define ROW_4       45
#define RULE_TOP    10
#define RULE_BOT    54
#define ROW_FOOT    56

// Print at most `cols` characters, so a long program name cannot run off the
// edge or wrap into the next line.
static void printClipped(int x, int y, const char* s, int cols = OLED_COLS)
{
    if (!s) return;
    oled.setCursor(x, y);
    for (int i = 0; i < cols && s[i]; i++) oled.write(s[i]);
}

static void drawBatteryIcon(int x, int y, int pct, bool charging)
{
    oled.drawRect(x, y, 14, 7, SSD1306_WHITE);
    oled.drawFastVLine(x + 14, y + 2, 3, SSD1306_WHITE);
    if (pct >= 0) {
        int w = (pct * 12) / 100;
        if (w > 0) oled.fillRect(x + 1, y + 1, w, 5, SSD1306_WHITE);
    }
    if (charging) {                     // a tiny bolt over the top
        oled.drawLine(x + 8, y,     x + 5, y + 4, SSD1306_WHITE);
        oled.drawLine(x + 5, y + 4, x + 9, y + 3, SSD1306_WHITE);
    }
}

static void drawTopBar(const UiInfo& in)
{
    oled.setTextSize(1);
    oled.setCursor(0, ROW_TOP);

    // Five columns, and the asterisk means "something is actually connected".
    switch (in.radio) {
        case RADIO_EDIT: oled.print(in.clients > 0 ? F("EDIT*") : F("EDIT ")); break;
        case RADIO_PLAY: oled.print(in.linkUp     ? F("PLAY*") : F("PLAY ")); break;
        default:         oled.print(F("OFF  ")); break;
    }

    // The status word sits between the mode and the battery icon: 12 columns.
    printClipped(34, ROW_TOP, in.linkText, 12);

    drawBatteryIcon(OLED_W - 16, ROW_TOP, in.battery, in.charging);
    oled.drawFastHLine(0, RULE_TOP, OLED_W, SSD1306_WHITE);
}

// The hint line has three things to say and room for one. Rotate it rather
// than cramming, which is what pushed it off the right edge before.
static void drawFooterHint(bool running)
{
    oled.drawFastHLine(0, RULE_BOT, OLED_W, SSD1306_WHITE);

    if (running) { printClipped(0, ROW_FOOT, "PROG hold = stop"); return; }
    switch ((millis() / 2500) % 4) {
        case 0:  printClipped(0, ROW_FOOT, "PROG tap = next"); break;
        case 1:  printClipped(0, ROW_FOOT, "PROG hold = start"); break;
        case 2:  printClipped(0, ROW_FOOT, "MODE = wifi/bluetooth"); break;
        default: printClipped(0, ROW_FOOT, "MODE hold = off"); break;
    }
}

static void drawProgressBar(int y, uint8_t pct)
{
    oled.drawRect(0, y, OLED_W, 8, SSD1306_WHITE);
    int w = (OLED_W - 4) * pct / 100;
    if (w > 0) oled.fillRect(2, y + 2, w, 4, SSD1306_WHITE);
}

static void fmtElapsed(char* out, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000;
    snprintf(out, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

// -----------------------------------------------------------------------------
static void drawIdle(const UiInfo& in)
{
    char buf[32];
    oled.setTextSize(1);

    snprintf(buf, sizeof(buf), "SLOT %d/%d", in.slot + 1, MAX_SLOTS);
    printClipped(0, ROW_1, buf);

    printClipped(0, ROW_2, in.slotUsed ? in.name : "<empty>");

    if (in.radio == RADIO_EDIT) {
        // "wifi:" + 16 columns is the most an SSID can take without wrapping.
        printClipped(0, ROW_3, "wifi:", 5);
        printClipped(30, ROW_3, in.ssid, 16);
        // Before anyone joins, the password is the useful thing to show.
        // Afterwards, alternate between the two addresses: the name is nicer to
        // type but only resolves if the phone actually uses our DNS - Private
        // DNS and DNS-over-HTTPS both bypass it - while the IP always works.
        // Showing only one of them would leave somebody stuck.
        if (!in.clients)                     printClipped(0, ROW_4, in.pass);
        else if ((millis() / 3000) % 2 == 0) printClipped(0, ROW_4, in.ip);
        else                                 printClipped(0, ROW_4, in.host);
    } else {
        snprintf(buf, sizeof(buf), "%d stored", in.slotsUsed);
        printClipped(0, ROW_3, buf);
    }

    drawFooterHint(false);
}

static void drawRunning(const UiInfo& in)
{
    char buf[32];
    oled.setTextSize(1);

    printClipped(0, ROW_1, in.name);
    drawProgressBar(ROW_2, in.percent);

    snprintf(buf, sizeof(buf), "step %u/%u", (unsigned)in.pc, (unsigned)in.total);
    printClipped(0, ROW_3, buf, 12);

    char t[12];
    fmtElapsed(t, sizeof(t), in.elapsedMs);
    printClipped(84, ROW_3, t, 7);

    if (in.trackCount > 1) {
        snprintf(buf, sizeof(buf), "%u tracks", in.trackCount);
        printClipped(0, ROW_4, buf, 10);
    } else if (in.loops) {
        snprintf(buf, sizeof(buf), "loop %lu", (unsigned long)in.loops);
        printClipped(0, ROW_4, buf, 12);
    }
    if (!in.linkUp) printClipped(78, ROW_4, "no link", 8);

    drawFooterHint(true);
}

void render(const UiInfo& in)
{
    if (!ok) return;

    uint32_t now = millis();
    if (now - lastDraw < 80) return;          // ~12 fps is plenty for an OLED
    lastDraw = now;

    oled.clearDisplay();
    drawTopBar(in);

    if (toastUntil && now < toastUntil) {
        oled.setTextSize(1);
        printClipped(0, ROW_2, toastMsg);
        oled.drawFastHLine(0, ROW_3, OLED_W, SSD1306_WHITE);
    } else {
        toastUntil = 0;
        if (in.running) drawRunning(in);
        else            drawIdle(in);
    }

    oled.display();
}

} // namespace UI
