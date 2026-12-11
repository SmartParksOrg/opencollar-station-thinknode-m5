# Licensing

This repository is MIT licensed, see `LICENSE`. This file lists what comes from elsewhere.

## The Smart Parks logo

The files in `assets/brand/`, and the bitmaps made from them, are the logo of Smart Parks. They are not covered by the MIT licence. A fork that is not Smart Parks' own should replace them.

## Third-party components

| Component | Use | Licence | In this repository |
| --- | --- | --- | --- |
| [ESP-IDF](https://github.com/espressif/esp-idf) v5.5.6 | SDK, FreeRTOS, drivers | Apache-2.0 | No, used at build time |
| [Smart Parks Protect](https://github.com/SmartParksOrg/smartparks-protect) `shared/shared/station_files.py` | Parser for the line-format test | MIT | No, fetched by `tools/fetch_protect_parser.sh` at a pinned commit |
| [ESP Web Tools](https://github.com/esphome/esp-web-tools) 10.5.2, with `esptool-js` and its other bundled dependencies | The installer on the Flash page of the station app | Apache-2.0 | No, fetched by `tools/build_station_app.py` at a pinned version and served with the station app, with its licence file |
| The GitHub mark, one SVG path from [Octicons](https://github.com/primer/octicons) | The source code link in the station app | MIT; the mark is GitHub's trademark | Yes, inline in `station-app/index.html` |
| [DejaVu Sans Mono](https://dejavu-fonts.github.io/) Bold, as a 10 x 18 pixel picture of 95 characters | The font of the status screen | Bitstream Vera and DejaVu licence: free to use, copy and embed, with the copyright notice kept with the font | Yes, as `components/ui/font_10x18.pbm`; DejaVu fonts are (c) 2003 Bitstream, Inc. and (c) 2006 Tavmjong Bah, with DejaVu changes in the public domain |

Allowed when a milestone needs them, not used yet:

| Need | Candidate | Licence |
| --- | --- | --- |
| SX1262 driver | Semtech `sx126x_driver` with an own HAL, or RadioLib | Clear BSD / MIT |
| JSON, base64 | ESP-IDF components or hand-written formatting | Apache-2.0 |
| LP0 and LoRaWAN framing | OpenCollar Edge firmware sources | See below; in `third_party/lp0_core` |

Any other dependency needs Tim's agreement first and a row in this file.

## Code that must not be used

Do not copy code from Meshtastic or GxEPD2. Both are GPL-3.0, which does not fit an MIT repository. That includes the Meshtastic web flasher. Pin numbers are facts and may be used; the board file is written from scratch.

## OpenCollar Edge firmware code

Reuse of code from `smartparks-opencollar-edge-fw` is agreed. IRNAS removes its copyright notices, so the firmware code may be reused without restriction (Tim, 2026-12-02).

Rules for every file taken:

- Record the source repository, branch, commit and path in the table below.
- Keep the origin in the header of the file.
- Do not remove or rewrite a copyright notice that is in a file. Which licence text the reused files finally carry is for Tim to name; until then the provenance table says what was agreed.
- Never copy the firmware's `settings.json` defaults for keys or addresses.
- Do not take `lib/lorawan_tools/AES-128_V10.c` and `Encrypt_V20.c`. They are by Ideetron B.V. under LGPL-3.0, third-party code that the agreement does not cover. The station uses the mbedTLS of ESP-IDF for AES and CMAC.
- The files taken so far carry a DEWESoft RealTime copyright notice. Tim confirmed on 2026-12-06 that this is in order and that there is full agreement to use and open-source the code (D31 in `docs/decisions.md`). The original notice stays in each file until the rights holders change it upstream.

### Provenance of reused files

| File here | Source repository | Branch | Commit | Source path | Notice |
| --- | --- | --- | --- | --- | --- |
| `third_party/lp0_core/include/lp0_codec.h` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_codec.h` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/include/lp0_crypto.h` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_crypto.h` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/src/lp0_codec.c` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_codec.c` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/src/lp0_crypto.c` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_crypto.c` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/include/lp0_timing.h` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `lib/lp0_communication/lp0_timing.h` | Carries an Irnas notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/src/lp0_timing.c` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `lib/lp0_communication/lp0_timing.c` | Carries an Irnas notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/include/lp0_profile.h` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_profile.h` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/src/lp0_profile.c` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_profile.c` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/include/lp0_channel_plan.h` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_channel_plan.h` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/src/lp0_channel_plan.c` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_channel_plan.c` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/include/lp0_handover.h` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_handover.h` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/src/lp0_handover.c` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_handover.c` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/include/lp0_signal.h` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_signal.h` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/src/lp0_signal.c` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `app/src/lp0/lp0_signal.c` | Carries a DEWESoft RealTime notice. Use and open-source publication agreed (Tim, 2026-12-06) |
| `third_party/lp0_core/include/lp0_scan_types.h` | smartparks-opencollar-edge-fw | fix/existing-lp0-implementation | `891dc4ae5ebc1a5a88701872051a4c5cbe2c447e` | `lib/lp0_communication/lp0_communication.h`, lines 76 to 102 and 116 to 161 | Carries an Irnas notice. Use and open-source publication agreed (Tim, 2026-12-06) |

Changes made to these files, also noted in each header:

- Their Zephyr, tinycrypt, LR11xx, Semtech modem and firmware library includes are replaced by `third_party/lp0_core/port/lp0_port.h` and `lp0_port_radio.h`.
- The two tinycrypt call sites in the codec and the crypto call `lp0_port_cmac()`.
- The LR-FHSS branch of `lp0_airtime_ms()` returns an error: the station's radio has standard LoRa only.

- `lp0_scan_types.h` holds only the operation and scan type definitions of the firmware's `lp0_communication.h`; the rest of that header belongs to its LR11xx radio layer.

Nothing else. The files under `port/` and `tests/` are this repository's own work: byte order helpers, AES-128 CMAC and the AES-128 block (the block for the test tracker's LoRaWAN frames, D92), the LoRa time on air from the SX1261/2 datasheet, the public parameter and region codes of the Semtech drivers, and a settings structure with only the fields a station has.

### Not taken, and not to be taken

`lib/lorawan_tools/AES-128_V10.c` and `Encrypt_V20.c` in the firmware are by Ideetron B.V. under LGPL-3.0. They are third-party code that no agreement with IRNAS covers. The station uses the mbedTLS of ESP-IDF for AES and CMAC.
