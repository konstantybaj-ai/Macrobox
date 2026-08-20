# MacroBox

A small programmable input device. Build sequences of keystrokes, mouse moves
and gamepad presses on your phone, store them on the device, and play them back
over Bluetooth to a PC, Mac, Linux box, Android phone or Steam Deck.

No app to install — the editor is a web page served by the device itself.

```
   phone or PC  ──WiFi──▶  MacroBox  ──Bluetooth HID──▶  your computer
   (block editor)          (stores + runs programs)      (sees a keyboard,
                                                          mouse and gamepad)
```

---

## What it does

- **Blocks or Python.** Build programs by tapping blocks, or write them as
  Python-style text. Both views edit the same program and convert either way.
- **Record instead of writing.** Press an on-screen pad, or plug in a real
  controller, and MacroBox writes the program from what you did.
- **Parallel tracks.** Up to four sequences run at once, so a program can hold
  a direction *while* tapping a button — impossible with a single timeline.
- **Ten programs** stored on the device, chosen with a button, no phone needed
  to run them.
- **Keyboard, mouse and gamepad** in one Bluetooth device.

```python
# ===== Track 1 =====
while True:
    key("ctrl+s")
    wait(30000)

# ===== Track 2 =====
while True:
    mouse_move(x=1, y=0, ms=100)
    mouse_move(x=-1, y=0, ms=100)
    wait(60000)
```

---

## Hardware

Anything with an **original ESP32** (ESP32-WROOM-32), a 128×64 SSD1306 display
and three buttons.

> **Not S3, C3, C6, S2 or H2.** Those are BLE-only. The standard firmware would
> work, but nothing else will, and the chip cannot be told apart from the
> original by the listing alone — check that it says **dual-core LX6**.

| Part | Spec | ~Cost |
|---|---|---|
| ESP32 devkit | ESP32-WROOM-32, **4 MB flash** | €5–7 |
| Display | 0.96" SSD1306, I²C, 128×64 | €2–3 |
| Buttons | 6×6 mm tactile ×3 | €0.10 |

### Wiring

| OLED | ESP32 | | Button | ESP32 |
|---|---|---|---|---|
| GND | GND | | PROG | GPIO 13 → GND |
| VCC | 3V3 | | MODE | GPIO 14 → GND |
| SCL | GPIO 22 | | POWER | GPIO 27 → GND |
| SDA | GPIO 21 | | | |

No resistors — those pins have internal pullups. A 6×6 tact switch has four
legs but only two circuits: **use two that are diagonally opposite**, or it
reads as permanently pressed.

Boards with different pinouts are selected in [`platformio.ini`](firmware/platformio.ini):
`generic`, `heltec` (WiFi Kit 32 **V2**), `tbeam` (LilyGO T-Beam).

---

## Build and install

```bash
cd firmware
pio run -e generic -t upload      # firmware
pio run -e generic -t uploadfs    # the editor
pio device monitor                # watch it boot
```

Needs [PlatformIO](https://platformio.org/install/cli).

---

## Using it

| Button | Press | Does |
|---|---|---|
| **PROG** | tap | next program |
| | hold | start / stop |
| **MODE** | tap | WiFi editor ↔ Bluetooth |
| **POWER** | hold | power off (press again to wake) |
| | double | restart |

**To write a program:** press MODE until the screen shows `EDIT`, join the WiFi
network **MacroBox** (password `macrobox1234`), and open
<http://192.168.4.1>. Build, then **Save**.

**To run it:** press MODE to reach `PLAY`, pair MacroBox from your computer's
Bluetooth settings, pick a slot with PROG, and hold PROG to start.

---

## Layout

```
firmware/
  platformio.ini        build environments, one per board
  src/
    branding.h          product name and WiFi credentials — one file to rebrand
    config.h            pins and tunables
    board.{h,cpp}       power chip, buttons, battery
    ui.{h,cpp}          OLED screens
    programs.{h,cpp}    storage and the execution engine
    controller.h        abstract output
    ble_hid.{h,cpp}     Bluetooth keyboard + mouse + gamepad
    portal.{h,cpp}      WiFi access point, HTTP API, status socket
    main.cpp            the state machine
  data/index.html       the entire editor, one self-contained file
tools/
  factory.py            production flashing with an end-of-line test
  serve.py              run the editor from localhost (needed for real gamepads)
  test-editor.js        tests for the program compiler
  test-pad.js           tests that drive the real page in a headless browser
web/install.html        browser-based installer for end users
```

### Three design decisions worth knowing

**One radio at a time.** WiFi and Bluetooth share one antenna and the RAM is
tight, so MacroBox is either in EDIT (WiFi) or PLAY (Bluetooth). That is why
the MODE button exists.

**Nothing calls `delay()` during playback.** Programs compile to a flat
instruction array with jump targets and run on a program counter with a small
loop stack. That is what makes *stop* instant and keeps the display and web
server responsive while a program runs.

**The editor has no external requests.** A phone joined to the device's access
point has no internet, so a single CDN reference would hang the page. Every
byte is inlined.

---

## Tests

```bash
node tools/test-editor.js firmware/data/index.html    # no dependencies
npm install jsdom && node tools/test-pad.js firmware/data/index.html
```

---

## Licence

MIT — see [LICENSE](LICENSE).

Third-party libraries have their own terms; one of them is LGPL and carries
conditions if you distribute binaries. See
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

MacroBox is not affiliated with, endorsed by, or connected to any games console
manufacturer.
