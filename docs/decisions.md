# Decisions

Every design decision is recorded here with its date and reason, as Smart Parks Protect does in its project plan. Add a row; do not rewrite an old one. A decision that replaces an earlier one says so.

D1 to D9 were taken by Tim on 2026-12-02 after the architecture review and are fixed. Do not reopen them. Their reasons are in the review; this table records the outcome.

| # | Date | Topic | Decision | Reason |
| --- | --- | --- | --- | --- |
| D1 | 2026-12-02 | Modes | LP0 first; the passive LP1 monitor is secondary | See the architecture review of 2026-12-02 |
| D2 | 2026-12-02 | Transmit | The station transmits only inside the LP0 protocol, never on LP1 | See the architecture review of 2026-12-02 |
| D3 | 2026-12-02 | LP0 code | LP0 protocol code comes from a shared portable C library taken from the collar firmware | IRNAS removes its copyright notices, so the firmware code may be reused without restriction (Tim, 2026-12-02) |
| D4 | 2026-12-02 | Repository | `SmartParksOrg/opencollar-station-thinknode-m5`, public, MIT, one repository per hardware type | See the architecture review of 2026-12-02 |
| D5 | 2026-12-02 | LP0 version | Target the released LP0 protocol version, not development v5 or v6 | See the architecture review of 2026-12-02 |
| D6 | 2026-12-02 | Transport | USB serial first, then BLE | See the architecture review of 2026-12-02 |
| D7 | 2026-12-02 | No web app | No embedded web app and no WiFi access point in the first release | See the architecture review of 2026-12-02 |
| D8 | 2026-12-02 | Keys | No LP1 session keys leave the server for now | See the architecture review of 2026-12-02 |
| D9 | 2026-12-02 | Station EUI | The EUI-64 is derived from the ESP32-S3 base MAC (insert `FF FE` in the middle of the EUI-48), printed as sixteen uppercase hex digits | See the architecture review of 2026-12-02 |
| D10 | 2026-12-06 | Attribution | Commits, tags, pull requests and issues carry the human author only. No assistant is author, committer or co-author, and no "generated with" lines. A `commit-msg` hook strips such lines | Tim, 2026-12-06. The same as Protect (its D28): git history shows who is responsible |
| D11 | 2026-12-06 | ESP-IDF | Pinned to v5.5.6, in `README.md`, `CLAUDE.md` and the CI container `espressif/idf:v5.5.6`. Changed by hand, in one commit | Tim, 2026-12-06. The newest 5.x line with the longest support left; one version for every developer and CI |
| D12 | 2026-12-06 | Frames partition | The `frames` partition has type `data`, subtype `undefined` (0x06), found by name | The handover's table says "data, custom". ESP-IDF reserves the other data subtypes for Espressif, and `undefined` is the documented one for an application's own data |
| D13 | 2026-12-06 | Transmit guard | `CONFIG_STATION_RADIO_TX_ENABLE`, off by default. While the tree has no transmit code, a build with the option on stops with an error, and CI checks the built configuration | Makes "no transmit in M1 to M3" a property of the build, not a promise |
| D14 | 2026-12-06 | Line-format test | CI parses station lines with Protect's `shared/shared/station_files.py` at commit `8ae4c5a7169113fb83e6a04f8ef17764a5650c93`, checked by SHA-256. The pin is in `tools/fetch_protect_parser.sh` | The contract is Protect's parser, not a copy of it. A pin makes a change in Protect a deliberate step here |
| D15 | 2026-12-06 | House rules | Protect's conventions hold here where they fit firmware: decisions recorded, documents and changelog in the same commit as the code, crash early, no quick fixes, built-in features first, synthetic test data, plain English without em dashes or title case, git hooks against secrets | Tim, 2026-12-06. One way of working across the Smart Parks repositories |
| D16 | 2026-12-06 | Web flasher | A small web page in `flasher/` installs the firmware from the browser over Web Serial, built on ESP Web Tools 10.5.2 (Apache-2.0). The Meshtastic web flasher is not reused. ESP Web Tools is fetched from the npm registry at a pinned version, checked by SHA-512, and not copied into the repository | Tim, 2026-12-06: users need a simple way to get the firmware on their M5, preferably the Meshtastic web flasher. That flasher is GPL-3.0, which this MIT repository must not copy (hard rule), and most of it is board selection we do not need. ESP Web Tools does the same job for one board and uses Espressif's `esptool-js` underneath |
| D17 | 2026-12-06 | Flasher image | The page flashes the build's own parts at the offsets of `flasher_args.json` (bootloader, partition table, OTA data, application), not one merged image, and asks the user before an erase | A merged image would overwrite `nvs` on every update. Without an erase, `cfg` and `frames` keep the station's settings and stored frames |
| D18 | 2026-12-06 | Flasher publication | The flasher is published on GitHub Pages by `.github/workflows/flasher.yml`, on a published release or by hand. Not published yet | The firmware must first be proven on unit B, with the flasher itself, and the firmware does nothing useful before M2. A public page that overwrites Meshtastic with a skeleton helps nobody |
