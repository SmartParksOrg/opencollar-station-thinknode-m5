# Roadmap

The sequence proves the radio link and the Protect round trip with the least code first: frames out over USB into the existing pipeline by M3, before any display, BLE or WiFi work. Milestones and acceptance criteria come from the architecture review of 2026-12-02, adjusted to the decisions in `docs/decisions.md`.

**Current: two units on the bench.** M1 is met on unit B (2026-12-11): the backup restored the original firmware, and the station firmware starts with the expander, power rails, PCB revision and SX1262 as expected. M2 runs: unit B received its first frame, from a RangerEdge on the LP0 discovery channel. Its criteria still need a tracker and a gateway. Unit A was backed up and flashed with the same firmware on 2026-12-11, to be the tracker in tests with unit B.

## Where the bench stands

Unit A is an LP0 tracker with an address and keys of its own; unit B is an LP0 station. On the evening of 2026-12-11 unit A offloaded its reports to unit B, 38 frames in all, each stored on the station and confirmed to the tracker, both at 22 dBm on one desk. That is this firmware's tracker against this firmware's station; a real tracker has not been tried. Unit B's export is read by Protect and Protect Go from their commits `51c6f98` and `1f11871` on; neither is deployed or released yet. Each row of what was seen is in the results table of `docs/hardware/thinknode-m5.md`.

On 2026-12-12 the firmware got its screens beside the status (offload, GNSS, identity), Bluetooth commands in a task of their own, and GNSS searches with a time limit, hot or cold; the Manage page got the whole tracker log and a GNSS card. Of these, the screens and Bluetooth with many stored frames are tried on a unit, and one cold search that ended at its limit. 

Later that day it got the tracker's log in flash (D115), a log screen (D116), the front light at start (D117) and two Bluetooth settings, always on and without a code (D118); the Manage page got a Bluetooth card, shows less text and fits a phone. On the units: a report and its confirmed mark stayed in unit A's flash over restarts and two updates, the log screen and the light at start were seen on both, and on unit B Bluetooth always on was reached from a phone with the code, with the code put away by button B and Bluetooth switched off from the menu. Connecting without a code, clearing the log and what always-on costs on the battery are not tried.

**The first file in Protect, 2026-12-13.** Tim saved unit B's 77 stored frames with the Manage page and uploaded the file to Protect on the dev server, which runs the code that reads LP0 version 6. All 77 were read and decoded under unit A's keys: 115 positions and 75 status reports. That is the path of M3 with this firmware's own tracker; a real tracker's frame is still to come. One status record had no time, from the firmware of the first evening; since then the tracker makes no report without the time (D120), and its status report carries its faults (D119). Both units run `3b6ac4c`, the firmware the station app offers. On unit A the first status report after the update had its time and no error bit; an error bit that is set, and the wait for the time, are not seen on a unit.

**The afternoon of 2026-12-12.** Unit A was away from unit B for some hours as a tracker, still with its log in memory, and was switched off and on by accident, which lost what it held; its oldest report after that is of 12:34 UTC. Back next to unit B it offloaded in one visit at 16:19 UTC: 22 reports in two full frames of 11. Decrypted with unit A's keys they are 8 status reports, one at every half hour from 12:34 to 16:04 UTC, and 14 positions from 13:15 to 16:14 UTC. What unit A counted before the offload was not written down, so the 22 are not compared with it. The lost reports are why the log moved to flash.

**The night of 2026-12-11 to 12.** Unit A stayed on as a tracker with unit B switched off, reporting a status every 30 minutes and a position at every fix, asked for every 10 minutes. In the morning unit B was switched on next to it, and unit A offloaded the night in one visit at 07:00 UTC: 30 reports in three frames, of 11, 11 and 8 reports. Decrypted with unit A's keys they are 19 status reports, one at every half hour from 22:40 to 06:40 UTC without a gap and two from before, and 11 positions, from the fixes the receiver got indoors. Nothing is missing on the station's side. What unit A itself counted was not written down before it was flashed again. Three frames fit one window of five, so an offload of more than one window is still to be seen.

Next, in this order:

1. **The first offload from a real tracker.** Set the power to 14 dBm, check that the LP0 radio settings match the tracker's, give the station the cluster key on the Manage page, and put a tracker next to it. It is not known whether the trackers' firmware 8.0.4 speaks the protocol version this station follows, development version 6 (D35): this test shows it. Record the station's log while it runs.
2. **Pull the stored frames** with the Manage page and upload the file to Protect on the dev server (M3, done by Tim).
3. **The checks that are still open in the results table:** an offload of more than one window, which needs more than 55 reports waiting; how long a GNSS fix takes outdoors, after a start and after ten minutes of sleep (D114); the blink of the blue LED for a frame, the low battery flash of the red LED on the battery, the battery voltage against a multimeter, the update over the cable, Bluetooth during an offload, the Flash page from an Android phone; connecting over Bluetooth without a code, what Bluetooth always on costs on the battery (D118), and a tracker switched off by the knob with reports waiting (D115).
4. **The M2 criteria:** LP1 frames against a ChirpStack gateway, the packet error rate, the DISCOVER pings of a tracker.

Found on the bench and not fixed yet:

| What | Where |
| --- | --- |
| The GNSS line of the status screen is cut off: `searching 0 sats` is longer than the 20 columns | `components/ui` |
| The Flash page's port list also offers a computer's built-in serial port; picking it gives "Failed to initialize". The list can be limited to USB serial chips | `station-app/index.html` |
| The flash runs in DIO mode at 80 MHz, though the chip has quad flash; the processor runs at 160 MHz. Neither is a fault | `sdkconfig.defaults` |
| The 8 MB of PSRAM is not used | `sdkconfig.defaults` |
| `tools/station.py` needs a serial port of Linux or macOS; on Windows the station is reached with the Manage page | `tools/` |
| A host gets the newest 120 reports of a tracker's log in flash (D115), not the whole log. The device menu has no line to clear the log | `components/lp0_tracker` |
| As a tracker the unit sends a DISCOVER every visit interval, 60 seconds by default, at 22 dBm on 869.15 MHz. That is the collar firmware's default; in Europe that sub-band allows 25 mW and 0.1 % of the time. Power and interval are settings, and whoever runs a unit sets them for the place (D58) | Settings |
| The sound and the menu's settings have not been confirmed on a unit, but for the Bluetooth line | `components/ui` |
| Protect Go's dependency audit fails on `tar` 7 under `electron-builder`; the fix is a major version | The Protect Go repository |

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

M4 waits for the released LP0 protocol version (decision D5), not for a licence. The LP0 station and tracker that are built follow development version 6 (D35) and are synced when the release lands. Passive reception needs none of it.

Preparation that needs no device:

| Step | State |
| --- | --- |
| A tool that turns the station's serial output into a station file for Protect (for M3) | Done: `tools/capture_station_file.py` |
| M6, the station's side: the command protocol over USB serial, with a resumable, confirmed hand-over of frames and the time from the host | Done (D45 to D47), with `tools/station.py` as the reference host. Protect Go's side is Protect Go's |
| The LP0 core as a portable library: codec and crypto, without Zephyr, with host tests | Done, in `third_party/lp0_core`, from development version 6 (D28, D31) |
| The LP0 core: frame timing, profile and channel plan | Done, in `third_party/lp0_core` (D33) |
| The LP0 core: handover timing and signal policy | Done (D37) |
| The LP0 station's protocol logic, tested through whole visits against a simulated tracker | Done, in `components/lp0_station` (D38 to D40) |
| The station joined to the radio: transmit in the radio driver behind the build option, the cluster key and the transmit counter in flash, stored frames with their `lp0` object | Done as the LP0 station variant (D41 to D43). Runs on unit B, which took offloads from unit A; not tried against a real tracker |
| The command window on port 34, and STATUS frames of the station's own | Not built, by decision (D66) |
| The station's position with every frame | Done (D66) |
| M5, on-device controls: status screen, two buttons, battery and USB power | Done (D48, D49), since then with a menu (D94). Runs on unit B |
| Power saving: the radio sleeps between listens while waiting for a tracker; GNSS sleeps after a fix | Done (D65), and for GNSS a search with a time limit, hot or cold, with a battery floor (D114). On unit B the station answers a tracker's DISCOVER with the radio asleep between listens, GNSS sleeps after a fix, and a cold search ended at its limit; the current is not measured, and the processor still stays awake |
| The station app's Manage page, over USB and Bluetooth: status, time, mode, LP0 settings, stored frames as a file | Done (D64). Tried on unit B over USB and Bluetooth, from Chrome on Windows |
| M6: the command protocol over Bluetooth LE, off until asked, with a code on the screen | Done (D53, D54, D87). Tried on unit B with the Manage page from Chrome on Windows |
| M7: firmware update over the cable with a checksum and rollback | Done (D51). Not run on a device |
| M7: signed images, Secure Boot, flash encryption | Not done and not planned (D60). A PIN for connecting may come later (D61) |
| M5: the clock chip and GNSS for time and position | Done (D50). Runs on units A and B. The station's own track is not stored yet |
| The LP0 core synced to the released protocol version | Open, waits for the release |

The default firmware does not transmit; the LP0 variant does, inside the LP0 protocol only.

## Station app

Beside the milestones: a web app with two pages, Flash and Manage (`station-app/`, D16 to D19, D64, D67). The steps below are those of the Flash page.

| Step | State |
| --- | --- |
| The page and its build, assembled in CI | Done |
| One install on unit B through the page, after the backup and restore of M1 are proven: the port is found, the board enters its bootloader by itself, the firmware boots | Done on unit B (2026-12-11), from Chrome on Windows |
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
