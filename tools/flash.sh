#!/bin/bash
# flash.sh — build, flash and monitor esp32-imp on an ESP32-S3 devkit.
#   tools/flash.sh [/dev/ttyUSB0 | /dev/ttyACM0]
# No argument: pick the USB-UART bridge port (QinHeng CH343/CH340 or
# Silicon Labs CP210x) from /dev/serial/by-id, never the ESP32-S3's own
# USB (303a:...).  On our bench devkit the CH343 bridge is the RIGHT-hand
# socket (its cdc_acm node is /dev/ttyACM0); the left-hand native-USB
# socket is not the console.
set -e
unset PYTHONPATH
cd "$(dirname "$0")/../firmware"
PORT="$1"
if [ -z "$PORT" ]; then
    for p in /dev/serial/by-id/usb-1a86_* /dev/serial/by-id/usb-10c4_* \
             /dev/serial/by-id/usb-0403_*; do
        [ -e "$p" ] && PORT="$p" && break
    done
fi
if [ -z "$PORT" ]; then
    for p in /dev/ttyUSB0 /dev/ttyUSB1; do
        [ -e "$p" ] && PORT="$p" && break
    done
fi
if [ -z "$PORT" ]; then
    echo "no USB-UART bridge port found (is the cable in the bridge socket?);" >&2
    echo "pass one explicitly: tools/flash.sh /dev/ttyUSB0" >&2
    exit 1
fi
echo "port: $PORT"
# (the IDF activate script refuses a shell whose $0 is not bash: bash -c)
bash -c 'unset PYTHONPATH; . "$HOME/.espressif/tools/activate_idf_v6.1.sh" >/dev/null 2>&1; exec idf.py -p "$1" flash monitor' bash "$PORT"
