#!/usr/bin/env python3
"""m0_bench.py — measure the ESP32's IMP speed (M0 gate).

reset -> boot (boot.simh runs GO) -> ^E -> SHOW TIME (t1) -> SET CPU NOIDLE
-> GO -> SECS wall -> ^E -> SHOW TIME (t2).   rate = (t2 - t1) / wall.

    python tools/m0_bench.py [/dev/ttyACM0] [SECS]

Needs pyserial: run with the ESP-IDF venv python.  Leaves the board at the
imp> prompt with idling restored.
"""
import re
import sys
import time

import serial

port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 10.0

ser = serial.Serial(port, 115200, timeout=0.05)
rx = b""


def read_for(t):
    global rx
    t0 = time.time()
    while time.time() - t0 < t:
        d = ser.read(4096)
        if d:
            rx += d


def send(b):
    ser.write(b)
    ser.flush()


def status():
    global rx
    rx = b""
    send(b"SHOW TIME\n")
    read_for(1.0)
    m = re.search(rb"Time:\s*(\d+)", rx)
    if not m:
        raise SystemExit("no SHOW TIME answer: %r" % rx[-200:])
    return int(m.group(1))


def stop():
    send(b"\x05")
    read_for(1.2)
    # wait for the prompt
    t0 = time.time()
    while b"imp>" not in rx and time.time() - t0 < 3.0:
        read_for(0.1)


# reset and let boot.simh run
ser.dtr = False
ser.rts = True
time.sleep(0.15)
ser.rts = False
read_for(0.5)
t0 = time.time()
while b"imp>" not in rx and time.time() - t0 < 8.0:   # boot: waits for the sim to be running
    read_for(0.1)
    if b"RESET ALL" in rx and b"imp>" not in rx and time.time() - t0 > 2.0:
        break
stop()
status()                                   # drain a prompt answer (not used)
t1 = status()
send(b"SET CPU NOIDLE\n")
read_for(0.3)
rx = b""
send(b"GO\n")
wall0 = time.time()
read_for(secs)
send(b"\x05")
wall1 = time.time()
read_for(1.5)
t2 = status()
rate = (t2 - t1) / (wall1 - wall0)
print("t1=%d t2=%d  dt_inst=%d  wall=%.2f s  -> %.2f M instr/s"
      % (t1, t2, t2 - t1, wall1 - wall0, rate / 1e6))
send(b"SET CPU IDLE=03360\n")
read_for(0.4)
send(b"GO\n")
read_for(0.2)
print("idle restored (GO)")
