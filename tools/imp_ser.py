#!/usr/bin/env python3
"""imp_ser.py — USB serial helper for the esp32-imp console (needs pyserial).

    python imp_ser.py PORT r w:12 s:STATUS w:1 s:GO w:10 h:05 w:1 s:STATUS

steps:  r           reset pulse (RTS on the devkit bridge)
        w:SECS      read and print for SECS seconds
        s:TEXT      send TEXT plus a newline (TEXT with \\x.. escapes)
        h:HEX       send raw bytes given in hex (h:05 = Ctrl-E)
Every received chunk is prefixed with [t=seconds since start].
Run with the ESP-IDF venv python: ~/.espressif/tools/python/v6.1/venv/bin/python
"""
import sys
import time

import serial


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    port = sys.argv[1]
    ser = serial.Serial(port, 115200, timeout=0.05)
    t_start = time.time()

    def stamp():
        return "[t=%6.2f] " % (time.time() - t_start)

    def pump(secs):
        t0 = time.time()
        while time.time() - t0 < secs:
            d = ser.read(4096)
            if d:
                txt = d.decode("latin1")
                sys.stdout.write(stamp() + txt.replace("\r", "").replace("\n", "\n" + stamp()))
                sys.stdout.flush()

    for st in sys.argv[2:]:
        if st == "r":
            ser.dtr = False
            ser.rts = True
            time.sleep(0.15)
            ser.rts = False
            time.sleep(0.05)
        elif st.startswith("w:"):
            pump(float(st[2:]))
        elif st.startswith("h:"):
            ser.write(bytes.fromhex(st[2:]))
            ser.flush()
        elif st.startswith("s:"):
            txt = st[2:].encode("latin1").decode("unicode_escape")
            ser.write(txt.encode("latin1") + b"\n")
            ser.flush()
            sys.stdout.write("\n" + stamp() + "-> " + txt + "\n")
            sys.stdout.flush()
    return 0


if __name__ == "__main__":
    sys.exit(main())
