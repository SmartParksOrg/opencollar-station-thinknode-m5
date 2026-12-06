# Licensing

This repository is MIT licensed, see `LICENSE`. This file lists what comes from elsewhere.

## Third-party components

| Component | Use | Licence | In this repository |
| --- | --- | --- | --- |
| [ESP-IDF](https://github.com/espressif/esp-idf) v5.5.6 | SDK, FreeRTOS, drivers | Apache-2.0 | No, used at build time |
| [Smart Parks Protect](https://github.com/SmartParksOrg/smartparks-protect) `shared/shared/station_files.py` | Parser for the line-format test | MIT | No, fetched by `tools/fetch_protect_parser.sh` at a pinned commit |

Allowed when a milestone needs them, not used yet:

| Need | Candidate | Licence |
| --- | --- | --- |
| SX1262 driver | Semtech `sx126x_driver` with an own HAL, or RadioLib | Clear BSD / MIT |
| JSON, base64 | ESP-IDF components or hand-written formatting | Apache-2.0 |
| LP0 and LoRaWAN framing | OpenCollar Edge firmware sources | See below |

Any other dependency needs Tim's agreement first and a row in this file.

## Code that must not be used

Do not copy code from Meshtastic or GxEPD2. Both are GPL-3.0, which does not fit an MIT repository. Pin numbers are facts and may be used; the board file is written from scratch.

## OpenCollar Edge firmware code

Reuse of code from `smartparks-opencollar-edge-fw` is agreed. IRNAS removes its copyright notices, so the firmware code may be reused without restriction (Tim, 2026-12-02).

Rules for every file taken:

- Record the source repository, branch, commit and path in the table below.
- Keep the origin in the header of the file.
- Until Tim has named the licence text these files carry, mark them "Smart Parks / IRNAS, notice removal agreed 2026-12-02".
- Never copy the firmware's `settings.json` defaults for keys or addresses.

### Provenance of reused files

| File here | Source repository | Branch | Commit | Source path | Notice |
| --- | --- | --- | --- | --- | --- |
| (none yet) | | | | | |
