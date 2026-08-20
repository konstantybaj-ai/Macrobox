// =============================================================================
//  branding.h - the only file you edit to rename the product
// =============================================================================
//
//  The product is called MacroBox. Nothing in any build carries a console
//  maker's name or trademark, including the development build - the console
//  emulation is a separate opt-in firmware, and its identifiers live only in
//  switch_bt.cpp, which is not compiled unless ENABLE_SWITCH_BT is set.
//
//  Verify before shipping, do not assume:
//
//      python tools/factory.py --env generic --build --merge-only
//        -> "trademark scan: clean"
//
// =============================================================================
#pragma once

#define PRODUCT_NAME   "MacroBox"
#define PRODUCT_TAG    "MacroBox Programmer"
#define BRAND_AP_SSID  "MacroBox"
#define BRAND_AP_PASS  "macrobox1234"     // >= 8 chars or the AP will not start

// The address people type instead of 192.168.4.1. The device's DNS server
// answers every lookup with its own address, so any name resolves - the only
// thing that matters is browser behaviour. ".box" is a real TLD, so a browser
// navigates to it; an invented suffix would land in a search box instead.
#define BRAND_HOSTNAME "macrobox.box"

// mDNS name -> macrobox.local. Windows and macOS resolve this for free;
// Android ignores mDNS entirely.
#define BRAND_MDNS     "macrobox"
