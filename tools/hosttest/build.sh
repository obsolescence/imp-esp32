#!/bin/bash
# hosttest build: the esp32-imp SIMH core + mini-SCP for this machine
set -e
export PATH=/usr/bin:/bin
cd "$(dirname "$0")"
ROOT=../..
INC=$ROOT/firmware/components/simh/include
SRC=$ROOT/firmware/components/simh/src
/usr/bin/gcc -std=gnu11 -O1 -g -DVM_IMPTIP -I "$INC" -I "$ROOT/firmware/main" -I shim \
    "$SRC/sched.c" "$SRC/console.c" "$SRC/util.c" "$SRC/stubs.c" "$SRC/link.c" \
    "$SRC/h316_cpu.c" "$SRC/h316_sys.c" "$SRC/h316_rtc.c" "$SRC/h316_imp.c" \
    "$SRC/h316_mi.c" "$SRC/h316_hi.c" "$SRC/h316_stddev.c" "$SRC/h316_dp.c" \
    "$SRC/h316_fhd.c" "$SRC/h316_lp.c" "$SRC/h316_udp.c" \
    "$ROOT/firmware/main/scpt.c" \
    host_platform.c host_flashfs.c host_main.c \
    -o hosttest -lm
echo "built hosttest"
