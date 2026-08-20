// =============================================================================
//  portal.h - WiFi access point + web editor + live status socket
// =============================================================================
//
//  Why a web app instead of a phone app:
//
//  The ESP32 can run WiFi or Bluetooth Classic comfortably, but running the
//  full Bluedroid stack and an access point and a web server at once on a
//  4 MB / 320 KB part is asking for trouble - they share one 2.4 GHz radio and
//  the RAM headroom disappears. So the device has two radio modes and switches
//  between them:
//
//      EDIT  - access point up, editor reachable, Bluetooth off
//      PLAY  - Bluetooth up, pretending to be a Pro Controller, WiFi off
//
//  The upside is that the "app" is just a page served off the device. Nothing
//  to install, no store, no BLE permission dance, works on any phone or laptop,
//  and it cannot go stale relative to the firmware because it ships with it.
//
//  Everything is inlined into one HTML file with no external requests, because
//  a phone joined to the device's AP has no internet to fetch a CDN from.
//
// =============================================================================
#pragma once
#include <Arduino.h>
#include <functional>

namespace Portal {

// Callbacks the main sketch fills in before begin().
extern std::function<bool(int slot, String& err)> onRun;
extern std::function<void()>                      onStop;
extern std::function<String()>                    statusJson;
extern std::function<void(int slot)>              onSelect;

bool begin();
void end();
void loop();

bool        active();
int         clients();
const char* ip();
const char* hostname();      // the friendly address, e.g. macrobox.box
const char* ssid();
const char* pass();

// Milliseconds since the last HTTP or socket activity - used for the idle
// timeout that drops the AP again.
uint32_t idleMs();

// Push a status frame to every connected browser.
void broadcastStatus();

} // namespace Portal
