# OpenCollar station for the ThinkNode M5

Open-source firmware that turns an [Elecrow ThinkNode M5](https://www.elecrow.com/) (ESP32-S3, SX1262) into a handheld OpenCollar station.

**Status: M1 bring-up.** The firmware powers the board, finds the I/O expander and asks the SX1262 for its status over SPI. It has not run on a device yet, and it does not receive. See `ROADMAP.md`.

## What it is

- **LP0 offload station (primary mode).** A tracker in range discovers the station and offloads its flash log, as it does to a RangerEdge station. The station holds the cluster master key only, stores each encrypted inner frame unchanged, and never decodes payloads.
- **Passive LP1 monitor (secondary mode).** Receive-only LoRaWAN listening on one channel and one spreading factor, for proximity: DevAddr, RSSI and SNR. No join, no ACK, no downlink, ever.
- **One file contract.** Every received frame is exported as a Semtech `rxpk` JSON line that [Smart Parks Protect](https://github.com/SmartParksOrg/smartparks-protect) parses without change. [Protect Go](https://github.com/SmartParksOrg/smartparks-protect-go) and Protect then work as they do for the SD card of an offload station. The format is in `protocol/station-line.md`.

## The radio does not transmit

In milestones M1 to M3 the station only receives. This is enforced at build time: the option `CONFIG_STATION_RADIO_TX_ENABLE` is off by default, there is no transmit code in the tree, and a build with the option on stops with an error. CI checks that the option is off in the built image.

From M4 the station transmits inside the LP0 protocol only. It never transmits on LP1.

## Supported hardware

| Board | Module | Radio | Status |
| --- | --- | --- | --- |
| Elecrow ThinkNode M5 | ESP32-S3, 4 MB flash, no PSRAM (to be verified) | SX1262 | Bring-up |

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
```

The host tests need Python 3.11 or newer and no packages. They parse station lines with Protect's own parser, pinned by commit.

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

The console is UART0 through the board's USB-UART bridge. Keep backups out of the repository; `*.bin` is ignored by git and refused by the pre-commit hook.

## Web flasher

`flasher/` holds a small web page that installs the firmware from Chrome or Edge over the USB cable, for people who do not want a toolchain. It is built on [ESP Web Tools](https://esphome.github.io/esp-web-tools/). It is not published yet: that waits for a test on a device and the first release (D18 in `docs/decisions.md`).

To try it with your own build:

```bash
python3 tools/build_flasher_site.py build flasher-site
python3 -m http.server 8000 --bind 127.0.0.1 --directory flasher-site
```

Then open `http://localhost:8000` in Chrome or Edge. Every CI run also keeps the assembled site as the artifact `flasher-site`.

## Contributing

- Read `CLAUDE.md` for the scope, the hard rules and the house style. They hold for people and for coding assistants.
- Install the git hooks once per clone: `git config core.hooksPath .githooks`.
- Design decisions go in `docs/decisions.md`, with date and reason.
- Security problems go through `SECURITY.md`, not the issue tracker.

## Licence

MIT, see `LICENSE`. Third-party code and its origin are listed in `LICENSING.md`.
