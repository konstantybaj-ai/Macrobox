// =============================================================================
//  config.h - all board-specific constants in one place
//  Target: LilyGO TTGO T-Beam (ESP32-D0WDQ6 + AXP192 PMU + NEO-6M + SX1276)
// =============================================================================
#pragma once
#include <Arduino.h>
#include "branding.h"

// =============================================================================
//  BOARD SELECTION
// =============================================================================
//  BOARD_TBEAM    LilyGO T-Beam. What this was developed on. Convenient, but
//                 you pay for a LoRa radio and a GPS that this firmware
//                 switches off - about $30 of board to use $8 of it.
//
//  BOARD_GENERIC  Plain ESP32 devkit + SSD1306 + one button. Same features,
//                 roughly a third of the cost. This is the build to sell.
//                 No power chip, so battery reporting simply reads -1.
//
//  Select with -D BOARD_GENERIC=1 in platformio.ini.
// =============================================================================
#if !defined(BOARD_GENERIC) && !defined(BOARD_TBEAM)
#define BOARD_TBEAM 1
#endif

#ifndef TBEAM_REV
#define TBEAM_REV 11
#endif

// ---------------------------------------------------------------- I2C bus ---
#ifdef BOARD_HELTEC_V2
  // Heltec WiFi Kit 32 V2: the OLED is soldered on, on its own I2C pins, and
  // it has a hardware reset line that MUST be pulsed or the panel stays dark.
  // Buy V2 and not V3 - V3 is an ESP32-S3, which has no Bluetooth Classic and
  // therefore cannot run the console firmware at all.
  #define PIN_I2C_SDA       4
  #define PIN_I2C_SCL      15
  #define PIN_OLED_RST     16
#else
  // T-Beam: the AXP PMU (0x34) and the OLED (0x3C) share this bus, and the
  // 4-pin header silkscreened "VCC GND SCL SDA" is exactly these pins.
  // Generic devkit: wire the OLED to the same two pins.
  #define PIN_I2C_SDA      21
  #define PIN_I2C_SCL      22
  #define PIN_OLED_RST     -1
#endif

#define I2C_ADDR_PMU       0x34
#define I2C_ADDR_OLED      0x3C

// ---------------------------------------------------------------- display ---
#define OLED_W            128
#define OLED_H             64
#define OLED_RESET_PIN     -1   // shares the board reset, no dedicated pin

// ---------------------------------------------------------------- buttons ---
//  Three buttons, grouped by what they are about rather than one action each:
//
//     PROG    tap  = next program
//             hold = start / stop it
//     MODE    tap  = EDIT (wifi) <-> PLAY (bluetooth)
//     POWER   hold = power off        (press again to wake)
//             x2   = restart
//
//  Wire each: button -> GPIO, other leg -> GND. No resistors needed: every pin
//  below has a real internal pullup, except the T-Beam's built-in button which
//  is on an input-only pin and already has an external one on the board.
//
//  A pin of -1 means "this board has no such button" - on the T-Beam, MODE and
//  POWER come from the AXP power key and the RST button instead.
#ifdef BOARD_GENERIC
  #define PIN_BTN_PROG     13
  #define PIN_BTN_MODE     14
  #define PIN_BTN_POWER    27
  #define PROG_HAS_PULLUP   1
#else
  #if TBEAM_REV >= 11
    #define PIN_BTN_PROG   38     // the board's own user button
  #else
    #define PIN_BTN_PROG   39
  #endif
  // The AXP power key covers MODE (short press) and off (long press, in
  // hardware). RST resets. So nothing extra needs wiring - but if you do wire
  // switches to these pins they take over.
  #define PIN_BTN_MODE     13
  #define PIN_BTN_POWER    25
  #define PROG_HAS_PULLUP   0     // external pullup on the T-Beam
#endif

// A bare tact switch shorts the pin to GND, so pressed = LOW and the internal
// pullup does the rest. Button *modules* (DFRobot Gravity and friends) usually
// do the opposite: they drive the pin HIGH when pressed and have their own
// pull-down. Set this to 1 for those, or every button reads as stuck down.
#define BTN_ACTIVE_HIGH     0

#define BTN_DEBOUNCE_MS    35
#define BTN_LONG_MS       700
#define BTN_DOUBLE_MS     350

// ------------------------------------------------------------------- misc ---
#ifdef BOARD_GENERIC
  #define PIN_PMU_IRQ      -1   // no power chip on a plain devkit
  #define PIN_LED           2   // the blue LED next to the USB socket
  #define LED_ACTIVE_LOW    0
#else
  #define PIN_PMU_IRQ      35   // AXP IRQ line -> lets us read the PWR key
  #define PIN_LED           4   // red LED on most T-Beam revisions
  #define LED_ACTIVE_LOW    1
#endif

// GPS (unused by this project, but powered down explicitly to save battery)
#define PIN_GPS_RX         34
#define PIN_GPS_TX         12

// ------------------------------------------------------------- behaviour ---
#define MAX_SLOTS          10   // program slots stored on the device
#define MAX_INSTR         512   // flattened instructions per program (all tracks)
#define MAX_LOOP_DEPTH      8   // nesting depth for repeat blocks
#define MAX_TRACKS          4   // sequences running at the same time

#define REPORT_INTERVAL_MS 15   // Pro Controller input report rate (~66 Hz)
#define DEFAULT_PRESS_MS   80   // button hold time if a block doesn't say
#define DEFAULT_GAP_MS     40   // idle gap inserted after every press

// ----------------------------------------------------------------- portal ---
#define AP_SSID          BRAND_AP_SSID
#define AP_PASS          BRAND_AP_PASS
#define HTTP_PORT          80
#define WS_PORT            81

// Auto-drop the WiFi access point after this long with nobody connected.
// 0 disables the timeout.
#define AP_IDLE_TIMEOUT_MS 300000UL     // 5 minutes
