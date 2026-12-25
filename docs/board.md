# Bench board (the devkit Oscar connected, 25 Dec 2026)

- ESP32-S3 (QFN56) rev v0.2, 40 MHz crystal, MAC ac:27:6e:aa:bf:70
- Embedded PSRAM 8 MB (AP_3v3) -- so an N8R8/N16R8-type module
  (not used by esp32-imp; sdkconfig has no PSRAM, 4 MB flash setting)
- Two USB-C sockets, ordered the other way round from the Espressif
  DevKitC-1 v1.1 drawing:
    RIGHT socket -> QinHeng CH343 USB-UART bridge (1a86:55d3), the
                    bridge that reaches UART0 (GPIO43/44) -- this is
                    the console/flash port
    LEFT socket  -> the ESP32-S3's own USB (303a:4001 USB-CDC from the
                    sketch that was running)
  The kernel's cdc_acm driver binds the CH343, so the bridge port
  appears as /dev/ttyACM0 (not ttyUSB0).
- esptool check passed on /dev/ttyACM0 (stub flasher ran, MAC read):
  cable and bridge are good.
- tools/flash.sh picks the port by USB id (1a86_ = QinHeng, 10c4_ =
  CP210x, 0403_ = FTDI) from /dev/serial/by-id, never 303a_.
