# OpenCollar station for the ThinkNode M5

Open-source firmware that turns an [Elecrow ThinkNode M5](https://www.elecrow.com/) (ESP32-S3, SX1262) into a handheld OpenCollar station.

**Status: runs on two units, not yet tried against a real tracker.** The firmware powers the board, shows the Smart Parks logo and the status screen, listens on one channel and prints every frame as a station line over USB serial. On two ThinkNode M5 units (2026-12-11) the M1 checks pass, and one unit as LP0 tracker has offloaded to the other as LP0 station. Reception and offload have not yet been checked against a real tracker. See `ROADMAP.md` and `docs/hardware/thinknode-m5.md`.

## What it is

- **LP0 offload station (primary mode).** A tracker in range discovers the station and offloads its flash log, as it does to a RangerEdge station. The station holds the cluster master key only, stores each encrypted inner frame unchanged, and never decodes payloads.
- **Passive LP1 monitor (secondary mode).** Receive-only LoRaWAN listening on one channel and one spreading factor, for proximity: DevAddr, RSSI and SNR. No join, no ACK, no downlink, ever.
- **One file contract.** Every received frame is exported as a Semtech `rxpk` JSON line that [Smart Parks Protect](https://github.com/SmartParksOrg/smartparks-protect) parses without change. [Protect Go](https://github.com/SmartParksOrg/smartparks-protect-go) and Protect then work as they do for the SD card of an offload station. The format is in `protocol/station-line.md`.

## Where the station fits

An OpenCollar tracker has two ways to get its data out. **LP1** is ordinary LoRaWAN: the tracker sends uplinks to a gateway when one is in range. **LP0** is the offload protocol: the tracker keeps everything in its flash log, and when it finds a station nearby it hands the log over. Both ways end in Smart Parks Protect, which holds the keys and does all decoding.

The ThinkNode M5 with this firmware is a station you carry in your hand. It does the same work as a fixed RangerEdge station, without an SD card: Protect Go reads it over the USB cable.

```mermaid
flowchart LR
    T["OpenCollar tracker<br/>(collar, ear tag)"]

    subgraph fixed["Fixed infrastructure"]
        GW["LoRaWAN gateway"]
        NS["LoRaWAN network server"]
        RE["RangerEdge station<br/>(SD card)"]
    end

    subgraph repo["This repository"]
        FL["Station app<br/>in the browser:<br/>Flash and Manage"]
        M5["ThinkNode M5 station<br/>handheld, with the<br/>station firmware"]
    end

    GO["Protect Go<br/>laptop in the field,<br/>works offline"]
    P["Smart Parks Protect<br/>server: keys, decoding,<br/>map, rules"]

    T -- "LP1: LoRaWAN uplinks" --> GW
    GW --> NS
    NS --> P
    T -- "LP0: flash log offload" --> RE
    T -- "LP0: flash log offload" --> M5
    T -. "LP1: heard passively,<br/>receive only" .-> M5
    FL -- "installs the firmware over USB;<br/>sets up and reads out<br/>over USB or Bluetooth" --> M5
    RE -- "station files<br/>on the SD card" --> GO
    M5 -- "station lines over<br/>USB serial, later BLE" --> GO
    GO -- "upload of<br/>station files" --> P

    classDef ours fill:#52735e,stroke:#2f4638,stroke-width:2px,color:#ffffff
    class FL,M5 ours
    style repo fill:none,stroke:#52735e,stroke-width:2px,stroke-dasharray:6 4
```

Green is what this repository builds: the firmware on the station, and the station app that puts it there and manages it. Everything else exists already.

| Part | What it does | Where it lives |
| --- | --- | --- |
| OpenCollar tracker | Collects positions and sensor data, encrypts every frame with its own keys, sends over LP1 and offloads over LP0 | OpenCollar Edge firmware, not here |
| LoRaWAN gateway and network server | The live path for LP1 uplinks | Existing infrastructure, not here |
| RangerEdge station | Fixed LP0 offload station that writes station files to an SD card | Not here |
| **ThinkNode M5 station** | Handheld LP0 offload station, and a passive listener for LP1 uplinks nearby. Keeps every frame encrypted and unchanged | **This repository** |
| **Station app** | A web app with two pages. Flash installs the station firmware on a ThinkNode M5 from the browser, over the USB cable. Manage shows a station's status, sets it up and saves its stored frames, over USB or Bluetooth | **This repository**, public at [smartparksorg.github.io/opencollar-station-thinknode-m5](https://smartparksorg.github.io/opencollar-station-thinknode-m5/) |
| Protect Go | Reads a station or an SD card in the field, shows the result on an offline map, uploads to Protect later | [smartparks-protect-go](https://github.com/SmartParksOrg/smartparks-protect-go) |
| Smart Parks Protect | Verifies, decrypts and decodes the frames, links them to animals, shows maps, runs rules | [smartparks-protect](https://github.com/SmartParksOrg/smartparks-protect) |

A station file can also be uploaded to Protect by hand, without Protect Go.

### What this repository builds

| Piece | Purpose | State |
| --- | --- | --- |
| Station firmware (`main/`, `components/`) | Runs on the ThinkNode M5: board support, the SX1262 radio, the e-paper with the Smart Parks logo, turning a received frame into a station line, sending lines to the host | Runs on two units: passive reception, the LP0 station and the LP0 tracker. Not tried against a real tracker |
| Station line format (`protocol/station-line.md`) | The contract with Protect: one JSON line per frame, parsed by Protect's own parser without change | Defined, tested in CI against Protect's parser |
| Serial protocol (`protocol/serial.md`) | How Protect Go reads a station over USB | Defined, with its commands, over USB and Bluetooth. `tools/station.py` and the Manage page speak it; Protect Go's side is Protect Go's |
| Station app (`station-app/`) | A web app with two pages: Flash puts the firmware on a ThinkNode M5 from the browser, Manage sets up and reads out a station over USB or Bluetooth | Public, with development builds. Both pages are tried on unit B from Chrome on Windows; Flash from an Android phone is not |

The station is a carrier and nothing more. It holds no tracker keys and cannot read what it carries, so a lost station gives away no animal's data. `ARCHITECTURE.md` describes the inside of the firmware.

## Transmitting

There are two firmwares. The one you build by default only receives: the option `CONFIG_STATION_RADIO_TX_ENABLE` is off, and without it the firmware holds no transmit command at all. CI checks that. It is flashed by cable; the station app does not offer it (D103).

A station that takes an offload must answer the tracker. That is the LP0 station variant, built with the option on:

```bash
idf.py -B build-lp0 -D SDKCONFIG=build-lp0/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lp0" build
```

It transmits inside the LP0 protocol only, never on LP1. As a station it only answers trackers. This is the firmware the station app offers. It listens until someone gives it a cluster key, runs on both units, and has not yet been tried against a real tracker.

Its radio settings are those of the collar firmware by default (EU868, 869.15 MHz, SF7 at 250 kHz) and can be changed on the station, with the Manage page or `lp0 set`; they must match the trackers. By default it sends at 22 dBm, as the collar firmware does. That is above the 25 mW most sub-bands between 863 and 870 MHz allow in Europe: whoever deploys a station sets the power the place allows.

### The LP0 tracker mode

The LP0 station firmware has one more mode, **LP0 tracker**: the M5 is a tracker itself (D91 to D93, D97 and D115 in `docs/decisions.md`). It makes a status message (port 4) at its interval, and at its position interval wakes the GNSS receiver for a new fix and makes a position from it (port 13), as a collar does. It keeps them in flash, so they survive a restart, and offloads them over LP0 when a station is in range. With two units, one is the tracker and the other the station, and no collar or RangerEdge is needed. It runs on unit A, which offloaded its reports to unit B (2026-12-11 and 12).

A device makes itself a device address and two session keys at its first start (D104); the card "Tracker settings" on the Manage page shows them, and you may enter your own there or with `tracker set`. It needs the cluster key, reply slots and radio settings of its stations. Then choose the mode LP0 tracker. In this mode the Manage page shows the tracker: what it is doing, where it is on a small map, and its log of reports with whether a station has confirmed each. What a station stores are LoRaWAN uplinks on port 29 under the tracker's address and keys; register a device with those in Protect to see them decoded.

Like a collar it keeps its messages in flash (D115): they survive a restart, each is marked once a station has confirmed it, and only the unconfirmed ones are offloaded. The log holds at least 2,550 messages; when it is full the oldest make room, and "Erase log" on the Manage page or `tracker clear` empties it. A status report carries the faults the M5 can know, in a collar's error bits (D119), and a tracker without the time makes no report until it has it (D120). What it does not have of a collar: it has no accelerometer, so the acceleration is zero; and it reports its type as a RangerEdge and its firmware as 8.0, the collar firmware whose messages it sends.

In this mode the M5 transmits by itself, a DISCOVER at every visit interval while messages wait. Set the power to what the place allows, and to something low when two units share a desk.

## Supported hardware

| Board | Module | Radio | Status |
| --- | --- | --- | --- |
| Elecrow ThinkNode M5 | ESP32-S3, 4 MB flash, 8 MB PSRAM (not used) | SX1262 | Runs on units A and B, PCB v2.0 |

The pins and their verification state are in `docs/hardware/thinknode-m5.md`. Other hardware gets its own repository.

## Build

The project is pinned to **ESP-IDF v5.5.6**. Use that version and no other.

With Docker, from the repository root:

```bash
docker run --rm -v "$PWD":/project -w /project espressif/idf:v5.5.6 idf.py build
```

With a local ESP-IDF v5.5.6 installation:

```bash
. $IDF_PATH/export.sh
idf.py build
```

The target (`esp32s3`), the flash size and the partition table come from `sdkconfig.defaults` and `partitions.csv`. `sdkconfig` is generated and not committed.

## Tests

```bash
tools/fetch_protect_parser.sh
python3 -m unittest discover -s tests/host -v
node --test tests/web/*.test.mjs
```

The host tests need Python 3.11 or newer, a C compiler (`cc`) and no packages. They parse station lines with Protect's own parser, pinned by commit.

## Flash and recovery

Make a full backup of the original firmware before the first write, and prove once that it restores:

```bash
esptool.py --port /dev/ttyUSB0 chip_id
esptool.py --port /dev/ttyUSB0 flash_id
esptool.py --port /dev/ttyUSB0 read_flash 0 0x400000 backup.bin
espefuse.py --port /dev/ttyUSB0 summary
```

Restore:

```bash
esptool.py --port /dev/ttyUSB0 write_flash 0 backup.bin
```

Flash this firmware and watch the log:

```bash
idf.py -p /dev/ttyUSB0 flash monitor
```

The console is UART0 through the board's USB-UART bridge, at 921600 baud. `protocol/serial.md` says what the station prints and which commands it takes. Keep backups out of the repository; `*.bin` is ignored by git and refused by the pre-commit hook.

## On the device

`docs/device-guide.md` shows every screen and explains the buttons and lights. In short:

After the Smart Parks logo the screen shows for eight seconds which device this is, a tracker's device address or the station EUI, and then the station's status: mode, state, frames saved and heard, the last sender with its signal, battery, time, EUI and firmware version. It refreshes at most once a minute, and on a button when it is out of date. The clock alone does not count, so the time shown can be a minute old.

- **Button A** (">"): the front light on for 30 seconds, as it is after the start (D117), and the status shown again when it is out of date; the knob on top sets the brightness. Held for a second and a half: Bluetooth on for ten minutes, or off. The screen then shows a four-digit code that a host must give; button B puts it away. With Bluetooth always on (D118) the long press only shows and hides the code.
- **Button B** ("O"): in LP0 station and LP0 tracker mode a short press goes to the offload screen: one large number, the messages a tracker still has to offload or the frames a station holds, and below it how the last visit went. The next press shows the log screen: what is in flash, a tracker's reports by kind, with the percentage of each that a station confirmed, or a station's stored frames and from how many trackers they came. The press after that, and in the other modes the first, shows the GNSS screen: how the receiver is doing, its satellites, the position and how old the fix is. Then comes the identity screen: a tracker's device address or the station EUI, large. One more press goes back to the status. Held for a second and a half: the menu. In the menu ">" goes to the next line and "O" chooses it.
  - **Actions:** what can be done now. For a tracker: "send now".
  - **About:** the Smart Parks logo, the firmware version and www.smartparks.org.
  - **Settings:** the mode; Bluetooth on or off (two more Bluetooth settings, always on and without a code, are on the Manage page: D118); GNSS always on or saving power; in the station variant the LP0 transmit power and the sound for stored frames. The mode has a page of its own: LP1 monitor, LP0 listen, and in the station variant LP0 station when it has its key and place, and LP0 tracker once it has the cluster key. The mode in use has a mark; Cancel changes nothing.

A menu nobody touches closes after half a minute. The e-paper changes without flashing; only at start, and now and then on the status screen to clean the panel, it flashes black and white for a moment (D99).

By default the GNSS receiver sleeps for half an hour after a fix, to save power, and the status screen then says "asleep": that means it had a fix. A search has a time limit: 200 seconds for a cold fix, the first after a start, and 65 seconds for a hot fix that follows a recent one; the Manage page sets both. A search that finds nothing shows as "no fix", and the receiver sleeps until the next one. On a battery below 3.3 V it does not search at all. Set GNSS to "always on" in the menu to watch it work. The GPS switch on the side of the M5 is followed: with it off the receiver sleeps and the station shows GNSS as switched off.

The knob on top also switches the station off and on.

The blue LED blinks three times when the station starts. After that it is about communication: it blinks for every frame the station receives, flashes every two seconds while Bluetooth waits for a host, and is lit steadily while a host is connected. The red LED is the board's own charging light while USB power is there. On the battery it gives a short flash every five seconds once the battery is low, below 3.5 V.

Everything else is set over the cable, see `protocol/serial.md`.

## Capture a file for Protect

Frames of an LP0 offload are stored on the station. `tools/station.py` reads them over the command protocol of `protocol/serial.md`, writes a file with the name Protect expects, and confirms them to the station only when the file is on disk:

```bash
python3 tools/station.py /dev/ttyUSB0 time            # give the station the time
python3 tools/station.py /dev/ttyUSB0 status
python3 tools/station.py /dev/ttyUSB0 pull captures   # read, save, then confirm
```

Frames the station only hears passively are printed live and not stored. `tools/capture_station_file.py` turns that live output into a file:

```bash
stty -F /dev/ttyUSB0 921600 raw -echo
python3 tools/capture_station_file.py captures < /dev/ttyUSB0
```

Upload the file from `captures/` to Protect. Captured files hold real device addresses: keep them out of the repository (`captures/` is ignored by git).

## Station app

The station app is a web app for Chrome or Edge, public at **https://smartparksorg.github.io/opencollar-station-thinknode-m5/**. It has two pages.

**1 · Flash** installs the firmware over the USB cable, for people who do not want a toolchain. It is built on [ESP Web Tools](https://esphome.github.io/esp-web-tools/). Until the first release it carries development builds of `main` that have not been validated on a device. It offers one firmware, the latest build of the LP0 variant (D103 in `docs/decisions.md`): step 1 connects the M5, step 2 names the version and step 3 flashes. It needs Chrome or Edge on a computer; ESP Web Tools also supports Chrome on Android over a USB cable, which is not tried with an M5 yet.

**2 · Manage** talks to a station over the USB cable or over Bluetooth: status, who the station heard, the mode, the LP0 settings with the cluster key (hidden until you ask for it), the GNSS search times, the newest stored frames with what can be read of each without its keys, and all stored frames as a file for Protect. The LP0 settings can be saved as a file, with or without the key, and given to another station. It follows a connected station by itself, keeps its clock in step and shows what the station is doing. A station in LP0 tracker mode is shown as a tracker: what it is doing, where it is on a small map from openstreetmap.org, and its whole log of reports. Its Demo card connects to a made-up device, to try the page without an M5: as an LP0 station with made-up settings and frames, or as an LP0 tracker with made-up reports. Adding `?demo=1` or `?demo=tracker` to the address does the same. For Bluetooth, hold the ">" button on the station until the screen shows a code, and type that code on the page. There is no pairing in the system's settings.

To try the app with your own builds:

```bash
python3 tools/build_station_app.py build-lp0 station-app-site
python3 -m http.server 8000 --bind 127.0.0.1 --directory station-app-site
```

Then open `http://localhost:8000` in Chrome or Edge. Every CI run also keeps the assembled app as the artifact `station-app-site`.

## Contributing

- Read `CLAUDE.md` for the scope, the hard rules and the house style. They hold for people and for coding assistants.
- Install the git hooks once per clone: `git config core.hooksPath .githooks`.
- Design decisions go in `docs/decisions.md`, with date and reason.
- Security problems go through `SECURITY.md`, not the issue tracker.

## Licence

MIT, see `LICENSE`. Third-party code and its origin are listed in `LICENSING.md`.
