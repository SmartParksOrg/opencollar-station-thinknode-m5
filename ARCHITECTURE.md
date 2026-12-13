# Architecture

This document says how the station is built and why. Decisions are in `docs/decisions.md`; the plan is in `ROADMAP.md`. The state column of the components says what has run on a device.

## Two modes

| | LP0 offload station (primary) | Passive LP1 monitor (secondary) |
| --- | --- | --- |
| Purpose | A tracker in range offloads its flash log to the station | Proximity: which DevAddr is near, with RSSI and SNR |
| Radio | Receives and, inside the LP0 protocol, transmits | Receives only. No join, no ACK, no downlink |
| Channel | LP0 discovery channel 869.150 MHz, SF7, 250 kHz, then the session's channel | One channel and one spreading factor, default 868.100 MHz, SF9, 125 kHz |
| Keys on the station | The cluster master key | None |
| Output | Station lines with the inner LoRaWAN frame, unchanged | Station lines with the frame as received |

The station transmits only inside the LP0 protocol and never on LP1. The default firmware does not transmit at all, see "Transmit" below.

## Data flow

```text
tracker --LoRa--> station --USB serial, later BLE--> Protect Go --upload--> Protect
                  (stores the frame,                 (reads it like        (verifies, decrypts,
                   never decodes it)                  an SD card)           decodes, attributes)
```

1. The tracker sends frames encrypted under its own keys. In LP0 they travel inside a transport that the station ends; the inner frame is an ordinary LoRaWAN uplink.
2. The station keeps each inner frame as received, with the reception metadata, as one station line.
3. Protect Go reads the lines from the station and holds them as a station file.
4. Protect receives the file and does everything that needs keys: the MIC, decryption, decoding and attribution.

## One file contract

Every frame leaves the station as one Semtech `rxpk` JSON line, defined in `protocol/station-line.md`. A file of such lines is named `STATIONEUI_unixseconds.jsonl`. Protect parses it with `shared/shared/station_files.py`, the same parser it uses for the SD card of a RangerEdge station, without change. CI runs that parser, pinned by commit, on lines this repository produces.

The station EUI is derived from the ESP32-S3 base MAC: `FF FE` is inserted in the middle of the EUI-48, and the result is printed as sixteen uppercase hex digits.

## Components

| Component | Responsibility | State |
| --- | --- | --- |
| `main` | Start order, and the one task that joins radio, capture and serial | Runs on units A and B |
| `components/board` | ThinkNode M5 pins, I/O expander, power rails, PCB revision detection | Runs on units A and B |
| `components/radio` | SX1262: a receive-only command set, and transmit behind the build option; the profiles; the radio task | Runs on units A and B, receiving and, in the LP0 variant, transmitting |
| `components/display` | E-paper (SSD1681): shows a 200 x 200 picture, with a full refresh that flashes or a fast update that does not (D99) | Runs on unit B: the logo, the status screen and the fast update |
| `components/ui` | The station's own controls: the logo at start, then which device this is and the status screen, with an offload, a GNSS and an identity screen beside it (D110 to D112); two buttons, and a menu with actions and settings, the mode among them (D94); the front light for 30 seconds after the start (D117) and after button A; the blue LED for a received frame and for Bluetooth, the red one for a low battery; the buzzer for a stored frame, when sound is on; the battery voltage and USB power. The screen is drawn by plain C that the host tests run. Lowest priority; a display error is logged and does not stop the station | Runs on unit B: status screen, menu, About, the GPS switch and the lights; on both units the log screen and the light at start. The sound is not tried on a device |
| `components/frame_log` | Received frames kept in the `frames` partition until a host has taken them: an append-only log of checksummed records. The last 64 KB of the partition are left to a tracker's log (D115). The log itself is plain C and runs in the host tests on a simulated flash, power cuts included | Runs on unit B: frames of an offload stored, kept across restarts and read by a host |
| `components/heard` | Who the station heard since it started: the last 16 senders, each with its frame count, the time of its last frame and that frame's signal. Kept in memory only; the frame log is the record that lasts. The list itself is plain C and runs in the host tests | Runs on unit B; its check against a tracker is open |
| `components/lp0_station` | What a station does in an LP0 visit: OFFER in its slot, ACCEPT with its channel, the switch, LINK_READY, DATA windows with reassembly, storage, receipts, FINISH. Plain C behind a small port; tested on the host against a simulated tracker | Logic tested on the host. On unit B it took the offloads of unit A as a tracker (2026-12-11). Not tried against a real tracker |
| `components/lp0_tracker` | The LP0 tracker, a mode of the LP0 station variant (D91, D97): what a tracker does in a visit, from DISCOVER to FINISH, and the messages it offloads, a status (port 4) and a GNSS position (port 13) packed as a collar packs its flash log into LoRaWAN uplinks on port 29. The messages are kept in flash (D115): a ring of 16 sectors at the end of the `frames` partition, each record with a flag that is cleared in place when a station has confirmed it, as the send flags of the collar firmware; a full ring erases its oldest sector, and only a clear empties it. Plain C behind a small port; tested on the host through whole visits against the station logic, and the log on a simulated flash with power cuts | Logic tested on the host. On unit A it offloaded its reports to unit B (2026-12-11). A log of more than one window is not tried yet. The log in flash runs on unit A: a report and its confirmed mark stayed over restarts and updates (2026-12-12); clearing it is not tried |
| `components/capture` | A frame and its metadata to a station line; the station EUI. The line writer is plain C and also runs in the host tests | Runs on units A and B |
| `components/control` | The station's commands: a line in, reply lines out, for any transport. The line format with its checksum is plain C and runs in the host tests | Runs on unit B, over USB serial and Bluetooth. The update over the cable is not run on a device |
| `components/timekeeping` | What time it is and where the station has it from: a host, the PCF8563 clock chip, GNSS. Also the station's position. When the GNSS receiver searches, and for how long, is a policy of its own (D114). That policy and the decoding of the chip's registers and the GNSS sentences are plain C and run in the host tests | Runs on units A and B: the clock chip, GNSS time and position, and the GPS switch. Of the fix policy of D114 only the time limit of a cold search is seen on a device |
| `components/transfer_ble` | The same commands over Bluetooth LE: a serial-like service, started only on request. No pairing: a host gives the code on the screen before the station takes its commands (D87). Two settings for a remote place (D118): always on, shown about once a second with the controller asleep between its events, and no code. The code check and the policy for on, off and pace are plain C and run in the host tests | Runs on unit B, always on included. Connecting without a code is not run on a device |
| `components/transfer_serial` | Station lines out over USB serial and command lines in, handed to `control` | Runs on units A and B |

`third_party/lp0_core` holds the portable LP0 library taken from the collar firmware: the codec, the crypto, the frame timing, the profile, the channel plan and the handover timing. The LP0 station and the LP0 tracker call it; it reaches the radio only through them.

Dependencies go one way: `radio` and `board` know nothing of `capture` or the transports, and `capture` knows nothing of the transports. `radio` gets its SPI host and pins from `board`; pin numbers are in `components/board/board_pins.h` only.

## Task model

There are six tasks of our own: `radio` (highest priority), `frames` (takes the radio's events, runs the LP0 station or tracker, makes lines), `serial` and `ble_cmd` (carry out the commands of a host over the cable and over Bluetooth), and at the lowest priority `ui` (buttons, battery, screen) and `gnss` (reads the receiver). Bluetooth, when it is on, runs in the tasks of ESP-IDF's own stack; those only collect a host's lines and send the replies (D109).

- **The radio task has the highest application priority and is the sole owner of the radio's SPI host.** No other task talks to the SX1262. LP0 timing depends on it.
- **The display has its own SPI host** on its own pins, so a slow e-paper refresh never delays the radio.
- **Storage comes before any receipt.** In an LP0 session the station writes a frame to flash, and only then confirms it to the tracker. A tracker may delete what the station confirmed, so a frame that is confirmed and not stored is lost for good.
- The radio task hands frames to the other tasks through a queue and never waits for a transport, a display or a host. When the queue is full the frame is dropped and counted.

## Transmit

The radio component has one option, `CONFIG_STATION_RADIO_TX_ENABLE`, off by default. Off, the firmware has no transmit code: the radio's command set holds no SetTx, no power amplifier setting and no write to the data buffer (D23). This is the published firmware.

On, the radio driver gets those commands behind one function, `radio_transmit()`, and its two callers are built: `components/lp0_station/lp0_station.c`, and `components/lp0_tracker/lp0_tracker.c` for the tracker mode (D91). The station answers and never starts; the tracker sends a DISCOVER by itself at its visit interval while it has messages. It sends a frame at a given time on the clock of the radio's own events, because a tracker counts its slots from the end of its own frame (D41). CI builds both variants and checks the option in each. The LP1 monitor has no transmit path in either.

## Partition table

For a 4 MB flash, in `partitions.csv`, used from the start so that a later OTA needs no repartitioning.

| Name | Type | Offset | Size | Use |
| --- | --- | --- | --- | --- |
| nvs | data, nvs | 0x9000 | 16 KB | ESP-IDF defaults |
| otadata | data, ota | 0xD000 | 8 KB | Which application slot boots |
| phy_init | data, phy | 0xF000 | 4 KB | RF calibration data |
| ota_0 | app | 0x10000 | 1536 KB | Application |
| ota_1 | app | 0x190000 | 1536 KB | Application, second slot (M7) |
| nvs_keys | data, nvs_keys | 0x310000 | 4 KB | Keys for encrypted NVS (M7) |
| cfg | data, nvs | 0x311000 | 60 KB | Station configuration, later the cluster master key |
| frames | data, undefined | 0x320000 | 896 KB | Frame log: 208 sectors, about 1,900 frames as station lines. The last 16 sectors, 64 KB, are a tracker's own log (D115) |

CI fails when the application image is larger than 90 % of 1536 KB.

## Power

The processor is always awake. Two parts sleep:

- **The radio**, while the LP0 station waits for a tracker: it listens for a short time and sleeps for a longer one, timed to the wake preamble of a DISCOVER (D65). A sleeping radio is woken before any command. In a visit, and in the passive modes, it listens without end.
- **The GNSS receiver**, after a search: it sleeps half an hour and then searches again, unless it is set to stay awake (D95). A search ends at a fix or at its time limit, short for a hot fix and long for a cold one; cold fixes that keep failing are tried less often, and a battery below 3.3 V stops the searching (D114).

Bluetooth is not started until it is asked for (D54), unless the station is set to have it always on: then it shows itself about once a second and the controller sleeps between its events (D118).

## Station app

A web app of two static pages, hosted on GitHub Pages and not on the station.

**Flash.** `station-app/index.html` is a static page that installs the firmware over Web Serial with ESP Web Tools. The page asks the browser for the USB port itself, as its step 1, and opens the installer's dialog with that port at step 3; the order of the steps is in `flash-flow.js`. `tools/build_station_app.py` puts it together with the parts of one build and a manifest. The page flashes the bootloader, the partition table, the OTA data and the application at the offsets of the build's `flasher_args.json`, as `idf.py flash` does. It does not write `nvs`, `cfg` or `frames`, so an update keeps a station's settings and stored frames unless the user chooses to erase.

**Manage.** `station-app/manage.html` is the second page. `station-protocol.js` holds the command protocol and the hand-over of frames, with no browser API in it, so the tests run it in Node. `station-settings.js` holds what the page offers for the settings and the settings file, tested the same way. `station-transports.js` carries the lines over Web Serial or Web Bluetooth. `station-demo.js` is a station made of JavaScript, for the demo mode and the tests.

## Deliberately not on the station

- **Device keys and LP1 session keys.** They stay on the server. A lost station gives away no tracker. The one exception is a device set up as a tracker, which holds the address and session keys its user gave it (D92).
- **Decoding.** The station never interprets a payload. Protect decodes, so a new firmware message needs no station update.
- **A web app or a WiFi access point.** Not in the first release. The transports are USB serial and Bluetooth LE.
