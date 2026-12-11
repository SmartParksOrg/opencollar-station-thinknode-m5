# Roadmap

The sequence proves the radio link and the Protect round trip with the least code first: frames out over USB into the existing pipeline by M3, before any display, BLE or WiFi work. Milestones and acceptance criteria come from the architecture review of 2026-12-02, adjusted to the decisions in `docs/decisions.md`.

**Current: first unit on the bench.** M1 is met on unit B (2026-12-11): the backup restored the original firmware, and the station firmware starts with the expander, power rails, PCB revision and SX1262 as expected. M2 runs: unit B received its first frame, from a RangerEdge on the LP0 discovery channel. Its criteria still need a tracker and a gateway. Unit A was backed up and flashed with the same firmware on 2026-12-11, to be the tracker in tests with unit B.

## Where the bench stands

Unit B runs the LP0 station variant of commit `9c2b6cd`, the build the station app offers. It has no cluster key yet, so it has never transmitted. Each row of what was seen is in the results table of `docs/hardware/thinknode-m5.md`.

Next, in this order:

1. **The first offload.** Set the power to 14 dBm, check that the LP0 radio settings match the tracker's, give the station the cluster key on the Manage page, and put a tracker next to it. It is not known whether the trackers' firmware 8.0.4 speaks the protocol version this station follows, development version 6 (D35): this test shows it. Record the station's log while it runs.
2. **Pull the stored frames** with the Manage page and upload the file to Protect on the dev server (M3, done by Tim).
3. **The checks that are still open in the results table:** the blink of the blue LED for a frame, the low battery flash of the red LED on the battery, GNSS outdoors with a fix, the battery voltage against a multimeter, the update over the cable, Bluetooth during an offload, the Flash page from an Android phone.
4. **The M2 criteria:** LP1 frames against a ChirpStack gateway, the packet error rate, the DISCOVER pings of a tracker.

Found on the bench and not fixed yet:

| What | Where |
| --- | --- |
| The GNSS line of the status screen is cut off: `searching 0 sats` is longer than the 20 columns | `components/ui` |
| The Flash page's port list also offers a computer's built-in serial port; picking it gives "Failed to initialize". The list can be limited to USB serial chips | `station-app/index.html` |
| The flash runs in DIO mode at 80 MHz, though the chip has quad flash; the processor runs at 160 MHz. Neither is a fault | `sdkconfig.defaults` |
| The 8 MB of PSRAM is not used | `sdkconfig.defaults` |
| `tools/station.py` needs a serial port of Linux or macOS; on Windows the station is reached with the Manage page | `tools/` |
| Some documents still describe the state before a unit was at hand: the out-of-scope list in `CLAUDE.md`, "two commands" in the README, `lp0_core` "called by nothing" and "added later" in `ARCHITECTURE.md`, the "now" column in `SECURITY.md`, a comment in `main/CMakeLists.txt` | The files named |

Asked for and not built yet (Tim, 2026-12-11):

| What | Where | Notes |
| --- | --- | --- |
| See the stored data in the app, in every mode. As a station: a table of the stored frames while connected, with what can be read of each without its keys: time, sender, size, signal, session, window and slot. As a tracker: its log of status and position reports, readable because the tracker made them itself; download the log; erase it | `station-app/manage.html`, `components/control`, `components/lp0_tracker` | A station can download its frames today, and a tracker shows its last 20 reports. Missing: the station's table, and download and erase for the tracker |
| The screens of the device in the documentation, as a short guide to using it: status, menu, GNSS, About, the Bluetooth code. Kept up to date when a screen changes | `README.md` or a page under `docs/`, pictures drawn by the host test's own code | The host tests already draw every screen with the real font, so the pictures can be made from the code |
| Sound from the buzzer when a station stores new LP0 frames, for a device that lies around or sits in a pocket. Off by default, switched on in the settings, on the device and in the app | `components/board`, `components/ui`, `components/lp0_station` | The buzzer is on GPIO9 by the board's pin list; not verified on a unit yet |

| Milestone | Depends on | Deliverables | Acceptance criteria |
| --- | --- | --- | --- |
| M0 Decisions and contracts | The review | Decisions taken and written down; LP0 version chosen (the released one); reuse of the firmware code agreed; station EUI scheme; the line format | Written decisions in `docs/decisions.md`. Open: a recorded station file of the released LP0 version decodes on the Protect dev server |
| M1 Hardware bring-up | Devices arrive | Chip, flash, PSRAM, GNSS revision and eFuses read; full flash backup; original firmware restored once from the backup; minimal ESP-IDF app with serial log; expander, power rails, SX1262 version register read | The backup restores to a working original unit B; unit A untouched; SX1262 answers on SPI |
| M2 Passive reception | M1 | Continuous RX with two switchable profiles; frames printed as station lines over USB serial; LP1 at 868.1 MHz SF9, LP0 discovery channel at SF7, 250 kHz | 100 % byte equality with the same frames seen by a ChirpStack gateway (LP1) on the channel listened to; packet error rate under 1 % at -100 dBm or stronger; DISCOVER pings of a role-1 tracker seen every interval |
| M3 End to end through Protect | M2, M0 | A captured file uploaded through offload files on the dev server; station registered as a device. Done by Tim, not by the firmware | A known tracker's frame verifies, decrypts and shows a position in Protect; the same file uploaded twice is answered as duplicate; an unknown DevAddr lands on Needs attention |
| M4 LP0 station protocol | M3, the released LP0 protocol version, the shared LP0 core | Discovery replies, session keys from the master key, DATA reassembly, receipts, channel handover | The firmware's protocol fixtures pass; 50 of 50 discoveries answered at bench range; one complete offload of at least 500 frames with zero missing frames against the tracker's own log; no transmission outside LP0 sessions in a 24 h spectrum capture |
| M5 Standalone station | M4 | Frame log in flash; GNSS time and position; RTC; e-paper status; buttons; storage-full behaviour | 100 battery pulls during offload with no acknowledged frame lost; 72 h continuous run without reset or leak; sequence numbers unique across 100 reboots; display shows counts, last DevAddr, RSSI and SNR, storage, battery, time source |
| M6 Protect Go integration | M5 | Protect Go reads a station over USB serial like a card; resumable transfer; live view; later BLE | A transfer interrupted 20 times resumes without loss or duplicate; an offload received in the field is on the offline map within 1 minute of connecting the cable, with the network off; a later upload to Protect creates no duplicate records |
| M7 Release hardening | M6 | Signed OTA with rollback; flash encryption and Secure Boot on production units; CI with size budget, host tests and protocol vectors; docs; GitHub release | Reproducible build from a tag; rollback after a deliberately bad image; security review items closed; field trial with real collars |
| Later | First release | LP1 capture channel and session history in Protect; WiFi direct upload; CAD scanning experiment; SX1302 hardware variant; other regions | Decided per item |

M4 waits for the released LP0 protocol version (decision D5), not for a licence. Passive reception needs none of it.

Preparation that needs no device:

| Step | State |
| --- | --- |
| A tool that turns the station's serial output into a station file for Protect (for M3) | Done: `tools/capture_station_file.py` |
| M6, the station's side: the command protocol over USB serial, with a resumable, confirmed hand-over of frames and the time from the host | Done (D45 to D47), with `tools/station.py` as the reference host. Protect Go's side is Protect Go's |
| The LP0 core as a portable library: codec and crypto, without Zephyr, with host tests | Done, in `third_party/lp0_core`, from development version 6 (D28, D31) |
| The LP0 core: frame timing, profile and channel plan | Done, in `third_party/lp0_core` (D33) |
| The LP0 core: handover timing and signal policy | Done (D37) |
| The LP0 station's protocol logic, tested through whole visits against a simulated tracker | Done, in `components/lp0_station` (D38 to D40) |
| The station joined to the radio: transmit in the radio driver behind the build option, the cluster key and the transmit counter in flash, stored frames with their `lp0` object | Done as the LP0 station variant (D41 to D43). Not run on a device, not tried against a tracker |
| The command window on port 34, and STATUS frames of the station's own | Not built, by decision (D66) |
| The station's position with every frame | Done (D66) |
| M5, on-device controls: status screen, two buttons, battery and USB power | Done (D48, D49). Not run on a device |
| Power saving: the radio sleeps between listens while waiting for a tracker; GNSS sleeps after a fix | Done (D65). Not run on a device; the processor still stays awake |
| The station app's Manage page, over USB and Bluetooth: status, time, mode, LP0 settings, stored frames as a file | Done (D64). Tried against a simulated station only |
| M6: the command protocol over Bluetooth LE, off until asked, with a code on the screen | Done (D53, D54, D87). Tried on unit B with the Manage page from Chrome on Windows |
| M7: firmware update over the cable with a checksum and rollback | Done (D51). Not run on a device |
| M7: signed images, Secure Boot, flash encryption | Not done and not planned (D60). A PIN for connecting may come later (D61) |
| M5: the clock chip and GNSS for time and position | Done (D50). Not run on a device. The station's own track is not stored yet |
| The LP0 core synced to the released protocol version | Open, waits for the release |

In M1 to M3 the radio does not transmit.

## Station app

Beside the milestones: a web app with two pages, Flash and Manage (`station-app/`, D16 to D19, D64, D67). The steps below are those of the Flash page.

| Step | State |
| --- | --- |
| The page and its build, assembled in CI | Done |
| One install on unit B through the page, after the backup and restore of M1 are proven: the port is found, the board enters its bootloader by itself, the firmware boots | Open |
| An update without erase keeps `nvs`, `cfg` and `frames` | Open, needs M5 to mean something |
| Published on GitHub Pages | Done, with a development build of `main` and a warning (D19) |
| Carries a release | Open, with the first release |

## Comparative tests with the two units

After M2: fixed channel against CAD scanning; SF9 against the fleet's actual settings; BLE against USB transfer; reception during transfer against reception alone; a range walk with one unit as reference. Each produces a number, not an impression.

## Targets for the first usable release

| Measure | Target |
| --- | --- |
| LP0 time to first contact, tracker in range, 300 s ping interval | Under 6 minutes in 95 % of trials |
| LP0 frames saved against frames the tracker marks confirmed | Equal, always |
| Raw payload integrity | Every stored frame's MIC verifies in Protect |
| Transfer reliability over USB | Zero loss, zero duplicates in 1,000 frames across 20 interruptions |
| Storage integrity after power loss | No corrupt record accepted; at most the unacknowledged tail lost |
| Protect ingestion | Every uploaded frame becomes a source event; repeats flagged as repeats |
| Long run | 7 days powered, receiving, no reset |
| Unintended transmissions | None on LP1 frequencies; LP0 only within sessions and status windows |
