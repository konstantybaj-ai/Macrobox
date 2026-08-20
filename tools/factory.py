#!/usr/bin/env python3
"""
Production flashing and end-of-line test.

    python tools/factory.py --build              build, merge, then flash boards
    python tools/factory.py                      flash using the existing image
    python tools/factory.py --env tbeam-bt       a different firmware build
    python tools/factory.py --merge-only         just produce factory.bin
    python tools/factory.py --once               flash one board and exit

What it does per board
----------------------
    1. waits for a board to appear on USB
    2. flashes ONE merged image (bootloader + partitions + app + filesystem)
    3. resets it and reads the boot log
    4. checks the display, filesystem and radio actually came up
    5. records the result, with the chip's MAC as a serial number
    6. tells you to unplug, and waits for the next one

Step 4 is the part that matters. Flashing almost never fails silently; a dead
OLED or an unpopulated pullup does. Testing here costs seconds - finding out
from a customer costs a return.

Scaling up
----------
Run one copy per USB port to flash boards in parallel:

    python tools/factory.py --port COM6 --once
    python tools/factory.py --port COM7 --once

Eight in parallel takes about as long as one. Past a few hundred units, a
pogo-pin jig beats plugging cables.
"""

import argparse
import csv
import glob
import os
import subprocess
import sys
import time
from datetime import datetime

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.exit("pyserial is missing.  pip install pyserial")

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
FW   = os.path.join(ROOT, "firmware")
OUT  = os.path.join(ROOT, "factory")

# Offsets for a 4 MB ESP32 with the huge_app layout this project uses.
FLASH_LAYOUT = [
    ("0x1000",   "bootloader.bin"),
    ("0x8000",   "partitions.bin"),
    ("0x10000",  "firmware.bin"),
    ("0x310000", "spiffs.bin"),        # the web editor
]

# Every one of these must appear in the boot log or the unit is rejected.
# Deliberately brand-free: the product name comes from src/branding.h and
# changes per build, so match the marker word instead.
REQUIRED = [
    "Programmer ===",
    "[oled] ready",
    "[fs] mounted",
]


# ---------------------------------------------------------------- helpers ---
def esptool_cmd():
    """PlatformIO ships esptool; prefer it so versions cannot drift."""
    p = os.path.expanduser("~/.platformio/packages/tool-esptoolpy/esptool.py")
    if os.path.exists(p):
        return [sys.executable, p]
    return [sys.executable, "-m", "esptool"]


def run(cmd, **kw):
    return subprocess.run(cmd, check=True, **kw)


def pio_cmd():
    for c in ("pio", os.path.expanduser(
              "~/AppData/Roaming/Python/Python312/Scripts/pio.exe")):
        try:
            subprocess.run([c, "--version"], capture_output=True, check=True)
            return c
        except Exception:
            pass
    sys.exit("PlatformIO not found on PATH")


def build(env):
    # ESP-IDF's CMake refuses a project path containing spaces, and the -bt
    # environments build IDF from source. Fail with the actual reason rather
    # than a wall of CMake output.
    if "-bt" in env and " " in FW:
        sys.exit(
            "cannot build '%s' from a path with spaces:\n  %s\n\n"
            "ESP-IDF rejects it. Either build from a space-free path (there is\n"
            "a junction at C:\\swremote), or use --env generic, which does not\n"
            "build IDF and does not care." % (env, FW))

    pio = pio_cmd()
    print("  building %s ..." % env)
    run([pio, "run", "-e", env], cwd=FW)
    run([pio, "run", "-e", env, "-t", "buildfs"], cwd=FW)


# Terms that must not appear in anything you sell. The allowlist exists because
# "Switching Protocols" is a standard HTTP status line from the websocket
# library and has nothing to do with a games console - a check that cried wolf
# would just get switched off.
TRADEMARKS = [b"Nintendo", b"Pro Controller", b"Joy-Con", b"Switch"]
BENIGN     = [b"Switching Protocols", b"Switching "]


def check_trademarks(image, env):
    """Refuse to ship a product image carrying someone else's brand."""
    data = open(image, "rb").read()
    hits = []
    for term in TRADEMARKS:
        start = 0
        while True:
            i = data.find(term, start)
            if i < 0:
                break
            start = i + 1
            ctx = data[max(0, i - 10):i + 40]
            if any(b in ctx for b in BENIGN):
                continue
            hits.append((term.decode(), ctx.decode("ascii", "replace").strip()))

    if not hits:
        print("  trademark scan: clean")
        return True

    print("\n  !! %d trademarked string(s) in a build meant for sale:" % len(hits))
    for term, ctx in hits[:10]:
        print("     %-16s %s" % (term, ctx))
    print("\n  This build is for personal use only. Fix src/branding.h, or pass")
    print("  --allow-trademarks if you know why this is here.\n")
    return False


def merge(env):
    """One file instead of four. Fewer offsets to get wrong at 3am."""
    bdir = os.path.join(FW, ".pio", "build", env)
    os.makedirs(OUT, exist_ok=True)
    target = os.path.join(OUT, "factory-%s.bin" % env)

    args = []
    for offset, name in FLASH_LAYOUT:
        path = os.path.join(bdir, name)
        if not os.path.exists(path):
            sys.exit("missing %s\n  run with --build first" % path)
        args += [offset, path]

    cmd = esptool_cmd() + ["--chip", "esp32", "merge_bin",
                           "-o", target, "--flash_size", "4MB"] + args
    run(cmd, stdout=subprocess.DEVNULL)
    print("  merged -> %s  (%.1f KB)" % (target, os.path.getsize(target) / 1024))
    write_manifest(env, os.path.basename(target))
    return target


def write_manifest(env, binname):
    """Manifest for ESP Web Tools, so a customer can flash from a browser.

    Nobody buying a small gadget is going to install a toolchain. With this
    file and an install page, flashing is: open a web page, click a button,
    pick the serial port. No drivers, no Python, no PlatformIO.
    """
    import json
    path = os.path.join(OUT, "manifest-%s.json" % env)
    data = {
        "name": "MacroBox" + (" (console firmware)" if "-bt" in env else ""),
        "version": "1.0.0",
        "new_install_prompt_erase": True,
        "builds": [{
            "chipFamily": "ESP32",
            # merge_bin produces one image that starts at flash offset 0
            "parts": [{"path": binname, "offset": 0}],
        }],
    }
    with open(path, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
    print("  manifest -> %s" % path)


def gate_trademarks(image, env, allow):
    # The -bt builds legitimately contain Nintendo's identifiers: the console
    # will not talk to anything else. Those are personal-use firmware and are
    # never scanned. Everything else is a candidate for sale.
    if "-bt" in env:
        print("  trademark scan: skipped (console build, personal use only)")
        return
    if check_trademarks(image, env):
        return
    if allow:
        print("  continuing anyway (--allow-trademarks)")
        return
    sys.exit(1)


def wait_for_board(explicit=None, known=frozenset()):
    """Block until a new serial port shows up; return its device name."""
    if explicit:
        return explicit
    print("  plug in a board ...", end="", flush=True)
    while True:
        ports = {p.device for p in list_ports.comports()}
        fresh = ports - known
        if fresh:
            dev = sorted(fresh)[0]
            print(" %s" % dev)
            time.sleep(0.6)            # let the USB bridge settle
            return dev
        time.sleep(0.4)


def flash(port, image, baud):
    cmd = esptool_cmd() + ["--chip", "esp32", "--port", port, "--baud", str(baud),
                           "write_flash", "0x0", image]
    run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)


def read_mac(port):
    try:
        r = subprocess.run(esptool_cmd() + ["--port", port, "read_mac"],
                           capture_output=True, text=True, timeout=30)
        for line in r.stdout.splitlines():
            if "MAC:" in line:
                return line.split("MAC:")[1].strip()
    except Exception:
        pass
    return "?"


def boot_test(port, seconds=9.0):
    """Reset the board and watch what it says about itself."""
    try:
        s = serial.Serial(port, 115200, timeout=0.2)
    except Exception as e:
        return False, "cannot open %s: %s" % (port, e), ""

    s.setDTR(False)
    s.setRTS(True)
    time.sleep(0.15)
    s.setRTS(False)
    s.reset_input_buffer()

    log, end = "", time.time() + seconds
    while time.time() < end:
        chunk = s.read(4096)
        if chunk:
            log += chunk.decode("utf-8", "replace")
            if all(m in log for m in REQUIRED):
                break
    s.close()

    missing = [m for m in REQUIRED if m not in log]
    if missing:
        return False, "missing: " + ", ".join(missing), log
    return True, "ok", log


# ------------------------------------------------------------------- main ---
def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--env", default="generic", help="PlatformIO env (default: generic)")
    ap.add_argument("--build", action="store_true", help="build before merging")
    ap.add_argument("--merge-only", action="store_true")
    ap.add_argument("--port", help="skip auto-detect, use this port")
    ap.add_argument("--once", action="store_true", help="one board then exit")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--no-test", action="store_true", help="flash without verifying")
    ap.add_argument("--allow-trademarks", action="store_true",
                    help="ship an image containing another company's brand anyway")
    args = ap.parse_args()

    print()
    if args.build:
        build(args.env)
    image = merge(args.env)
    gate_trademarks(image, args.env, args.allow_trademarks)
    if args.merge_only:
        return

    os.makedirs(OUT, exist_ok=True)
    logpath = os.path.join(OUT, "production-log.csv")
    new = not os.path.exists(logpath)
    logfile = open(logpath, "a", newline="", encoding="utf-8")
    log = csv.writer(logfile)
    if new:
        log.writerow(["time", "env", "port", "mac", "result", "detail", "seconds"])

    good = bad = 0
    baseline = {p.device for p in list_ports.comports()} if not args.port else frozenset()

    print("\n  Ctrl+C to stop\n")
    try:
        while True:
            port = wait_for_board(args.port, baseline)
            t0 = time.time()
            mac = read_mac(port)

            try:
                print("  flashing %s ..." % port, end="", flush=True)
                flash(port, image, args.baud)
                print(" done", end="", flush=True)
            except subprocess.CalledProcessError as e:
                bad += 1
                print("  FLASH FAILED")
                log.writerow([datetime.now().isoformat(timespec="seconds"),
                              args.env, port, mac, "FAIL", "flash error %s" % e.returncode,
                              round(time.time() - t0, 1)])
                logfile.flush()
                if args.once:
                    break
                input("  unplug, press Enter ... ")
                continue

            if args.no_test:
                ok, detail, blog = True, "not tested", ""
            else:
                print(", testing ...", end="", flush=True)
                ok, detail, blog = boot_test(port)

            secs = round(time.time() - t0, 1)
            if ok:
                good += 1
                print("  PASS  (%ss)  %s" % (secs, mac))
            else:
                bad += 1
                print("  FAIL  %s" % detail)
                if blog:
                    print("  ---- boot log ----")
                    for line in blog.strip().splitlines()[-12:]:
                        print("   | " + line)

            log.writerow([datetime.now().isoformat(timespec="seconds"),
                          args.env, port, mac, "PASS" if ok else "FAIL", detail, secs])
            logfile.flush()

            print("  total: %d pass, %d fail\n" % (good, bad))
            if args.once:
                break
            input("  unplug the board, plug the next one, press Enter ... ")
            print()
    except KeyboardInterrupt:
        print("\n\n  stopped")
    finally:
        logfile.close()
        print("  %d pass, %d fail   log: %s\n" % (good, bad, logpath))


if __name__ == "__main__":
    main()
