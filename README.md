# esp32-imp — the IMP replica on an ESP32-S3 instead of a Raspberry Pi

The BBN/Honeywell 316 IMP simulator (the SIMH H316 build the IMP replica
runs on Linux) ported to run directly on an ESP32-S3: same IMP 3050
firmware image, same device emulation (CPU, SYS, RTC, WDT, IMP, MI1-5,
HI1, TTY, PTR/PTP, CLK, DP, FHD, LP), same boot-script command
vocabulary — on a devkit's WiFi, without a Pi.

Working directory: `~/Documents/imp/esp32-imp`. Nothing in the public
`obsolescence/imp` repo is touched.

## Status (2026-12-25, on the bench devkit)

- Firmware builds for esp32s3 with ESP-IDF v6.1: app ~1.0 MB (50 % of the
  2 MB app partition free), static DRAM 255,490 of 341,760 bytes.
- Runs on the ESP32-S3 devkit (see docs/board.md): boots from flash,
  simhfs defaults written on first boot, boot.simh runs to GO.
  STATUS: station=2 pc=003360 lights=177400 dev_int=1400000.
- M0 bench (240 MHz CPU, -O3, sim core on core 1, sim_instr in IRAM):
  1.10 M instructions/s with SET CPU NOIDLE.  boot.simh therefore sets
  "dep cpu idleips 1000000": sim time then tracks the wall clock
  (10 s -> time ~9.3 M; the IMP code needs ~1 M with the 20 us RTC).
- WiFi (WIFI <ssid> <pass>, NVS): connected, IP 192.168.0.144; TCP 1968
  prompt and TCP 23 teletype both work from the LAN.
- M2 modem line up: mi1 attached to an x86 IMP 3 on the bench
  (attach -u mi1 11102:192.168.0.166:11103) the lamps step
  177400 -> 077400, mi1 RXTOT/TXTOT count, pc back in the idle loop.
  NOTE: attach the modem line *before* GO (in boot.simh) — a line
  attached interactively after the IMP program has started never came
  up (41 M instructions run, lamps still 177400; with the attach line
  in boot.simh the lamps changed at ~27 M).
- M2 host interface: HI2 restored (HI_NUM=2; the zoo's real hosts are at
  host index 1 -> hi2; +16 KB).  With the ESP32 as IMP 2 of the arpatest
  network (x86 IMP 3 + IMP 4 and the two linux-ncp ncpd hosts on the
  laptop; boot.simh = arpa gen's imp2.simh with 192.168.0.166 and the
  idle lines): lamps 075400 (line 1 up + host lamp), hi2 RXTOT/TXTOT
  tick, ncp-ping 68 -> "Reply from host 104, 25-59 ms", and a real
  ncp-telnet session from HOST-2 to HOST-4 ("Welcome to Unix", shell).
  So the whole path HOST-2 - hi2 - ESP32 IMP 2 - mi1 - IMP 3 - IMP 4 -
  hi2 - HOST-4 works.
- M5 arpanet-zoo integration: cages/esp32imp + tools/esp32imp-node.py in
  ~/Documents/x5/arpanet-zoo (IMP entry: {"number": 2, "cage": "esp32imp",
  "esp32": "<board ip>"}).  arpa gen writes the board's boot.simh; the
  node's window is the bridge (console TCP 1968, status pushes UDP
  imp-status 19000+n); the board's STATUS text is the zoo's H316_STATUS
  format.  Tested with the arpatest network (ESP32 = IMP 2): arpa test
  3/3 PASS, arpa status shows lines/interfaces/routes, arpa ping host-4
  3 of 3 echoes, arpa telnet host-4 a shell session, arpa web's
  /api/status shows its counters.
- Not yet: UART links (M2b), panel driver (deferred), the ~16 KB
  datagram path (lwIP pbuf sizing not stressed).
- Hardware front panel driver is deliberately left for later: this is the
  simulator side only (M1/M2).

## Layout

    firmware/                     ESP-IDF project (idf.py build)
      main/                       app_main.c, scpt.c (mini-SCP), platform_esp32.c
                                  (USB console + 2 streams), streams.c (TCP 1968/23),
                                  config.c (simhfs flash files), wifi.c, impdefaults.c
      components/simh/            H316 sources from obsolescence/imp src/open-simh/H316
        include/                  SIMH headers + platform.h (the seam)
        src/                      sched.c console.c util.c stubs.c link.c + h316_*.c
      simhfiles/                  impconfig.simh, impcode.simh, boot.simh
                                  (flash defaults; generated into impdefaults.c)
    tools/gen_defaults.py         simhfiles/* -> firmware/main/impdefaults.c
    tools/build.sh                idf.py build helper (filters output)
    tools/flash.sh                idf.py -p PORT flash monitor
    tools/hosttest/               host build + smoke test of the same core
    .hermes/plans/                the implementation plan

## What replaces what

| Linux (Pi)                        | ESP32-S3 (this firmware)                     |
|-----------------------------------|----------------------------------------------|
| simh `h316` binary + scp.c        | H316 sources + mini-SCP (scpt.c): RESET SET  |
|                                   | DEPOSIT EXAMINE ATTACH DETACH DO GO STOP SHOW |
| `/opt/imp/*.simh` files           | `simhfs` flash partition (GET/PUT/DIR/SAVE)  |
| serial console on the Pi          | USB UART0 (CP2102 socket) + TCP :1968 prompt |
| TTY device 004 = IMP teletype     | same device; USB (after GO) + TCP :23        |
| TMXR UDP packet lines (h316_udp)  | link.c: lwIP UDP sockets, same UDP_PACKET    |
| sim_timer RTC calibration         | instruction-paced: `SET CPU IDLE=03360`,     |
|                                   | sim_rtcn_get_time = esp_timer, 5 M instr/s    |
| panel driver (board_imp.c)        | deferred (M3); h316_panel.c glue kept         |

### Console

- USB (UART0, devkit CP2102 socket): starts at the `imp>` prompt; `GO`
  (in boot.simh) switches the USB port to the IMP teletype; Ctrl-E
  returns to the prompt (stops the sim). That is the SIMH terminal
  convention.
- TCP 1968: the `imp>` prompt only (prompt clients always get prompt
  output, whatever the USB port shows).  A Ctrl-E from a 1968 client stops
  the simulation too, like Ctrl-E on the USB console.
- TCP 23: the IMP teletype only (raw stream).
- Up to 4 clients per TCP port, shared, no auth (same as PiDP-8).

### Boot script

The flash partition holds the same files the Linux simulator uses. On
first boot the firmware writes the built-in copies (impdefaults.c):

- `impconfig.simh` — the generic IMP configuration, unmodified from
  obsolescence/imp src/arpatest/impcode/impconfig.simh
- `impcode.simh` — the 1973 IMP 3050 firmware, 8,194 deposit lines
- `boot.simh` — the node script (the ESP32 `impN.simh`): station number,
  the three deposits, device enabled/disabled, `attach` lines for the
  links, `set cpu idle=03360`, `go`.

Edit over the console: `GET boot.simh`, `PUT boot.simh` (end with a
line containing only `.`), `REBOOT`. `SAVE` rewrites boot.simh from the
current state (station, enabled devices, attach endpoints).

Status: `STATUS` prints the arpanet-zoo's H316_STATUS text (what a Linux
IMP's status file holds; cages/esp32imp reads it): `time`, `sim run 0|1`,
`hiN attached ready rx tx`, `miN attached rx tx`, `mem 165 <64 octal
routing-table words>`.  `STATUS DEST <ip> <port>` pushes that text to the
zoo by UDP once a second (the zoo's config emitter writes
`status dest <zoo address> <port class imp-status>` into boot.simh);
`STATUS DEST OFF` ends it.  `SHOW STATUS` (or `INFO`) is the human line:
station, pc, lights, dev_int, dev_enb, sim time, wifi.

Link endpoints (same syntax as the Linux `impN.simh` attach lines):

    attach -u mi1 11102:192.168.2.10:11112    UDP: local port:host:remote port
    attach -u hi1 20102:192.168.2.20:21102

## Memory-related changes from the Linux build (all marked esp32-imp)

- HI_NUM 4 -> 1 (HI2..HI4 were built but never used; each HIDB carries a
  rxdata buffer — 3 x 16 KB saved).
- MAXDATA 16384 -> 8192 words (16 KB): the largest UDP packet the IMP
  host/modem interface handles; halves HIDB rxdata and the UDP_PACKET
  buffer. The Linux sim uses 16384.
- h316_udp.c: one shared `static UDP_PACKET pkt` (not on the task stack).
- MT and the NCC exhibit (tty1) are not compiled (sim_tmxr/sim_tape
  not needed); sim_devices[] lists the built devices.
- UDP devices: absent devices in SET lines (MT, HI2..HI4...) are ignored
  so the stock impconfig.simh runs unchanged.
- lwIP's udp_send() collides with h316_udp.c's udp_send(): renamed
  imp_udp_send.  C23: prototypes added for the udp_* functions.
- The simh core seam: sched.c (SIMH delta queue, instruction time),
  console.c (TTY char translation + teletype stream), util.c, stubs.c
  (idle, RTC time via esp_timer, breakpoints off, sim_fio subset),
  link.c (the TMXR packet-line API on lwIP UDP sockets).
- The CPU idles in the IMP background loop (03360 = IRS BACKX) and the
  wall clock comes from esp_timer: imp_idle()/udp_wait() pace the
  instructions at cpu_idle_ips (5000000, SET CPU IDLEIPS=<dec> to
  change) — no throttling timer.

## Build / flash / test

    sh tools/build.sh                 # firmware build (idf.py build)
    tools/flash.sh /dev/ttyUSB0       # flash + monitor
    python3 tools/gen_defaults.py     # after editing firmware/simhfiles/*
    bash tools/hosttest/build.sh      # host smoke test
    tools/hosttest/hosttest firmware/simhfiles STATUS "EXAMINE P"

Host test (no board): runs boot.simh for SIM_RUN_SECS (default 3) then
executes its argv as mini-SCP commands; prints PC, WDT lights, station,
dev_int and a few memory words after the stop. Expected:
`pc=003360 lights=177400 station=2 dev_int=1400000`.

## Sizes (measured 25 Dec 2026, ESP-IDF v6.1, esp32s3)

    app binary        1,003,456 B   (51 % of the 2 MB app partition free)
    static DRAM       255,490 B  of 341,760 B  (86 KB left for heap)

## Still to do (next milestones)

- M0: done on the devkit — 1.10 M instr/s at 240 MHz (floor ~1 M, target
  5 M not reached); IDLEIPS 1,000,000 set in boot.simh.  Further speed
  would need IRAM for more of the sim core or a faster module.
- M2: done on the bench — WiFi up, mi1 UDP line to an x86 IMP 3 comes
  up (lamps 177400 -> 077400, counters tick); hi2 to a Linux NCP host
  (arpatest 3-IMP network: ncp-ping and ncp-telnet HOST-2 -> HOST-4
  work).  Still to do: the ~16 KB datagram path (lwIP pbuf sizing not
  stressed yet).
- M2b: UART link backend (`attach -u miN uart:1:1000000`); 3 UARTs.
- M3: front panel driver (deferred).
- M4: power switch behaviour, status for the zoo, update path.
- M5: done (cages/esp32imp, the bridge tools/esp32imp-node.py, the config
  emitter in the cage's config(): run/gen/impN.simh is the board's boot.simh).
