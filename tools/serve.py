#!/usr/bin/env python3
"""
Serve the editor from localhost so a real controller can be used.

Why this exists
---------------
Browsers only expose the Gamepad API on a secure origin. The board serves the
editor over plain http://192.168.4.1, so an Xbox/PlayStation/generic pad is
invisible to that page no matter what you plug in - the on-screen pad works,
but a real controller cannot.

localhost is treated as a secure origin. So: serve the same file from here,
open http://localhost:8000, and the Gamepad API comes alive.

The page still talks to the board for saving and running. It does that across
origins via the ?device= parameter, which the firmware permits with CORS
headers.

Usage
-----
    python tools/serve.py                    # board at 192.168.4.1
    python tools/serve.py --device 10.0.0.5  # board somewhere else
    python tools/serve.py --port 9000
    python tools/serve.py --no-browser

Your PC must be joined to the board's wifi ("SwitchRemote") for saving and
running to work. Without it the editor still records and writes Python - you
just copy the code across by hand.
"""

import argparse
import functools
import http.server
import os
import sys
import webbrowser

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.normpath(os.path.join(HERE, "..", "firmware", "data"))


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        # No caching, or you will spend an afternoon debugging an edit that the
        # browser quietly refused to load.
        self.send_header("Cache-Control", "no-store, must-revalidate")
        super().end_headers()

    def log_message(self, fmt, *args):
        sys.stderr.write("  %s\n" % (fmt % args))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--device", default="192.168.4.1",
                    help="address of the board (default: 192.168.4.1)")
    ap.add_argument("--no-browser", action="store_true")
    args = ap.parse_args()

    index = os.path.join(DATA, "index.html")
    if not os.path.exists(index):
        sys.exit("index.html not found at %s" % index)

    url = "http://localhost:%d/index.html?device=%s" % (args.port, args.device)

    handler = functools.partial(Handler, directory=DATA)
    try:
        srv = http.server.ThreadingHTTPServer(("127.0.0.1", args.port), handler)
    except OSError as e:
        sys.exit("cannot bind port %d: %s" % (args.port, e))

    print()
    print("  editor   %s" % url)
    print("  board    %s" % args.device)
    print("  files    %s" % DATA)
    print()
    print("  Gamepad API works here because localhost counts as a secure origin.")
    print("  Join the 'SwitchRemote' wifi so saving and running reach the board.")
    print("  Ctrl+C to stop.")
    print()

    if not args.no_browser:
        webbrowser.open(url)

    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        print("\n  stopped")


if __name__ == "__main__":
    main()
