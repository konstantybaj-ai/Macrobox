# Saved programs

The ten program slots live in SPIFFS on the device at `/p/<slot>.json`. These
are the slots as they were read back off the board — a backup, not something
the firmware reads at build time.

| Slot | Name                 | What it does                                              |
|------|----------------------|-----------------------------------------------------------|
| 0    | Beanch shiny hunting | Taps A on one track while the left stick holds down on another |
| 1    | A spam               | Plain A press on a loop                                    |
| 2    | 4 zone               | PLUS, stick right, A — with a second track tapping A       |
| 3    | 1000 battles         | Holds ZL for a second per cycle while a second track taps A |
| 4    | Quick travel         | PLUS, stick left, then eight A presses                     |

## Reading them back off a board

With the board in EDIT mode, joined to its wifi (`MacroBox` / `macrobox1234`):

    curl http://192.168.4.1/api/list
    curl "http://192.168.4.1/api/prog?slot=0"

Over USB instead, with the whole filesystem dumped and unpacked:

    python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32 \
        --port COM6 --baud 460800 read_flash 0x310000 0xE0000 spiffs.bin

    ~/.platformio/packages/tool-mkspiffs/mkspiffs_espressif32_arduino.exe \
        -u unpacked -s 0xE0000 -p 256 -b 4096 spiffs.bin

The offset and size come from `firmware/partitions.csv`.

## Putting one back

    curl -X POST "http://192.168.4.1/api/prog?slot=0" --data-binary @0.json
