# Third-party notices

MacroBox links the libraries below. Their licences apply to their own code and
must travel with any binary you distribute — including firmware images you host
for download.

| Library | Licence | Used for |
|---|---|---|
| [ArduinoJson](https://github.com/bblanchon/ArduinoJson) | MIT | reading and writing programs |
| [Adafruit SSD1306](https://github.com/adafruit/Adafruit_SSD1306) | BSD-3-Clause | the OLED |
| [Adafruit GFX](https://github.com/adafruit/Adafruit-GFX-Library) | BSD-3-Clause | drawing on the OLED |
| [Adafruit BusIO](https://github.com/adafruit/Adafruit_BusIO) | MIT | I²C helper for the above |
| [XPowersLib](https://github.com/lewisxhe/XPowersLib) | MIT | AXP192/AXP2101 power chips |
| **[arduinoWebSockets](https://github.com/Links2004/arduinoWebSockets)** | **LGPL-2.1** | live status in the editor |
| [Arduino core for ESP32](https://github.com/espressif/arduino-esp32) | LGPL-2.1 | the framework |
| [ESP-IDF](https://github.com/espressif/esp-idf) | Apache-2.0 | Espressif's SDK |

## The one that carries conditions

**arduinoWebSockets and the Arduino ESP32 core are LGPL-2.1.** Distributing a
compiled firmware image that links LGPL code obliges you to let the recipient
replace that component — in practice, publishing the complete source of this
project satisfies that, which is what this repository does.

If you ever ship a closed-source binary, that obligation does not go away, and
you would need to replace those libraries first.

## MIT and BSD

Permissive. Keep the copyright notices — they are inside each library's own
source, which is preserved when you distribute this repository or link to it
from a download page.
