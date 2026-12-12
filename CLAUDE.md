# Working in this repository

Firmware that turns an Elecrow ThinkNode M5 (ESP32-S3, SX1262) into a handheld OpenCollar station. Read `README.md` and `ARCHITECTURE.md` first. This file holds the scope and the rules. They hold for people and for coding assistants.

**Ask Tim for decisions as questions, at the moment they come up (D56).** Give the options and a recommendation; do not settle his choices by a default in a summary.

**Ask before widening scope.** When a task needs something outside the current scope, a new dependency, or a change to a fixed decision (D1 to D9 in `docs/decisions.md`), stop and ask Tim.

## Scope

Milestones M1 to M3, and what Tim has added since (below). The LP0 station (M4) is built on development version 6 of the protocol (D35); its sync to the released version waits for that release, not for a licence. Passive reception needs none of it.

- **M1 Hardware bring-up:** minimal app, serial log, board file, power rails, SX1262 answers on SPI.
- **M2 Passive reception:** continuous RX with two switchable profiles, frames printed as station lines over USB serial.
- **M3 End to end:** a captured file is accepted by Protect on the dev server. This step is done by Tim, not by the firmware.

State today: M1, M2 and the LP0 station of M4 are written and build. On unit B the M1 checks pass. On 2026-12-11 unit A as LP0 tracker offloaded to unit B as LP0 station: both transmit, and frames were stored and confirmed; on 2026-12-12 a night's and an afternoon's reports followed, and both units run the firmware the station app offers. M2's acceptance criteria and an offload from a real tracker have not been tried. `ROADMAP.md` says where the bench stands and what comes next. The protocol follows development version 6 (D35).

Allowed in parallel, only if Tim asks for it: preparing the portable LP0 core (`lp0_codec`, `lp0_crypto`, `lp0_security`, `lp0_channel_plan`, frame timing, `lorawan_tools`) as a library without Zephyr or LR11xx dependencies, with the firmware's own fixtures as tests. Take it from the branch and commit Tim names, and expect to re-sync when the release version lands.

In scope since 2026-12-06 (Tim): the Smart Parks logo on the e-paper at start (D20), and the public station app (D19). In scope since 2026-12-11 (Tim): the LP0 tracker mode, a mode in its own right that also serves to try a station with the second M5 (D91 to D93, D97).

Two ThinkNode M5 units are at hand (2026-12-11). Unit B is the test unit: backed up, restored once and flashed with this firmware; its backup is kept outside the repository. Unit A was backed up and flashed with this firmware on 2026-12-11, after the restore was proven on unit B; its backup is kept outside the repository too. What `docs/hardware/thinknode-m5.md` does not record as verified is still "not run on a device"; do not present such code as working.

Built on Tim's request, beyond M1 to M3: the LP0 station on the air, the frame log in flash, GNSS and the clock chip, the status screen with its menu and buttons, Bluetooth with its two settings for a remote place (D118), the tracker's log in flash (D115), and the update over the cable.

Out of scope until told otherwise: WiFi, signed images, Secure Boot and flash encryption (D60), and the command window on port 34 with the station's own STATUS frames (D66).

## Hard rules

- Do not copy code from Meshtastic or GxEPD2 (GPL-3.0). Pin numbers are facts and may be used; write the board file yourself.
- Code from `smartparks-opencollar-edge-fw` may be reused. For every file taken, record the source repository, branch, commit and path in `LICENSING.md`, and keep the file's origin in its header. Ask Tim which licence text the reused files carry once IRNAS has removed its notices; until then mark them "Smart Parks / IRNAS, notice removal agreed 2026-12-02".
- Never take `AES-128_V10.c` or `Encrypt_V20.c` from the firmware's `lorawan_tools`: they are Ideetron's, under LGPL-3.0. Use the mbedTLS of ESP-IDF.
- Never copy the firmware's `settings.json` defaults for keys or addresses, and never commit keys, real device addresses, EUIs of deployed devices, or captured field data. Test data is synthetic.
- Never touch production systems. The Protect dev server is read-only for you.
- Transmit is guarded by `CONFIG_STATION_RADIO_TX_ENABLE`, which is off by default and stays off in `sdkconfig.defaults`. The station app offers one firmware, the latest build of the LP0 variant (D103); the receive-only build stays in CI and is flashed by cable. All transmit code sits inside that guard and is reached only through `radio_transmit()`, called only by the LP0 station and by the LP0 tracker of the same firmware (D91). Never transmit on LP1 (D41).
- All code, comments, docs and issues in English.
- Record every design decision in `docs/decisions.md` with date and reason.
- The two devices: make a full backup of a unit's original flash before the first write, as was done for units A and B. Keep backups out of the repository.
- Dependencies: ESP-IDF, for the SX1262 Semtech `sx126x_driver` with an own HAL or RadioLib, and ESP Web Tools for the station app. Anything else: ask first and add it to `LICENSING.md`.
- The station app is public (D19). Before the first release it is published by hand from `main` with the `station-app` workflow; never publish a build whose CI is not green.

## Git

- Commits, tags, pull requests and issues carry the human author only, from the local git configuration. An assistant is never author, committer or co-author. No `Co-Authored-By` trailers, no "generated with" lines, no session links (D10).
- Install the hooks once per clone: `git config core.hooksPath .githooks`. Never bypass them with `--no-verify`.
- Commit messages: a short imperative first line, a blank line, then why the change is needed.
- A branch whose name ends in `-local` is never pushed; the `pre-push` hook refuses it. Use such a name for work that must not be published yet.
- The LP0 core from the collar firmware may be published (D31). Keep the firmware's files as close to their source as possible, record every file in `LICENSING.md`, and leave their copyright notices alone.
- Small logical commits. Ask Tim before pushing to `main`, opening a branch or opening a GitHub issue.

## Build and test

ESP-IDF is pinned to **v5.5.6** (D11). To change the version, change `README.md`, this file, `LICENSING.md` and `.github/workflows/ci.yml` in one commit.

```bash
# Build, in the pinned container
docker run --rm -v "$PWD":/project -w /project espressif/idf:v5.5.6 idf.py build

# The LP0 station variant, which may transmit
docker run --rm -v "$PWD":/project -w /project espressif/idf:v5.5.6 idf.py -B build-lp0 -D SDKCONFIG=build-lp0/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lp0" build

# Image size gate: the application must stay under 90 % of the ota_0 partition
python3 tools/check_image_size.py build/opencollar-station-thinknode-m5.bin partitions.csv

# Host tests, Python 3.11 or newer and a C compiler, no packages
tools/fetch_protect_parser.sh
python3 -m unittest discover -s tests/host -v

# Web app tests, Node 20 or newer, no packages
node --test tests/web/*.test.mjs

# The station app, served on localhost for Chrome or Edge
python3 tools/build_station_app.py build-lp0 station-app-site
python3 -m http.server 8000 --bind 127.0.0.1 --directory station-app-site

# Flash and monitor
idf.py -p /dev/ttyUSB0 flash monitor
```

CI runs the same steps and also checks that the transmit option is off in the built configuration.

## Definition of done

- The firmware builds without warnings in the pinned container and the host tests pass.
- New behaviour that can be tested on a host has a host test. Fixtures are synthetic and say so.
- Documents are updated in the same commit as the code: `ARCHITECTURE.md` for mechanisms, `protocol/` for anything a host or Protect sees, `docs/hardware/thinknode-m5.md` for what was verified on a device, `docs/decisions.md` for choices, `CHANGELOG.md` under Unreleased.
- A hardware fact is used in code only with its row in `docs/hardware/thinknode-m5.md`; note there when it was verified.

## The Smart Parks logo

Never split, recompose, recolour or filter the logo (D21). Use the official files in `assets/brand/` as they are; on a dark ground use the official white variant. No mark without the name.

## House style

Taken from Smart Parks Protect (D15).

1. **Crash early and loudly.** Check every `esp_err_t`; use `ESP_ERROR_CHECK` where there is no sensible recovery. No silent failures.
2. **Prefer simple solutions and built-in features.** Use what ESP-IDF offers before writing or adding code. If a built-in option is close but not enough, stop and discuss.
3. **No quick fixes.** Fix a problem so that it holds for every unit and PCB revision, not only the one on the desk.
4. **Clean repository.** No redundant Markdown files, no generated files, no dead code.
5. **Short and clear documentation.** Write like a person: simple, direct sentences, no filler.
6. **No em dashes and no double hyphens in text.** Use commas, colons, semicolons or separate sentences.
7. **No title case.** Capitalise the first word of a sentence or heading and proper nouns only.
8. **Direct and honest communication.** If something is a bad idea, say so and say why.
9. **Python in `tools/` and `tests/`:** type hints everywhere, standard library only unless agreed.
10. **C:** C from the ESP-IDF toolchain defaults, one component per responsibility, public API in `include/`, `static` for everything else, no pin numbers outside `components/board`.
