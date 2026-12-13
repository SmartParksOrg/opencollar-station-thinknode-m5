# Changelog

All notable changes to this firmware are recorded here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and versions follow [semantic versioning](https://semver.org/).

## Unreleased

### Added

- The project skeleton: an ESP-IDF v5.5.6 project for the ESP32-S3 with the partition table of the first release, a main application that boots to a log line, and the components `board`, `radio`, `capture` and `transfer_serial`.
- The compile-time option `CONFIG_STATION_RADIO_TX_ENABLE`, off by default.
- The documents: architecture, roadmap, decisions, licensing with a provenance table, the security policy, the hardware facts of the ThinkNode M5, the station line format and the serial protocol.
- Host tests that parse synthetic station lines with the parser of Smart Parks Protect, pinned by commit.
- GNSS health: `status` reports the receiver's state, the satellites it uses and the precision of its fix; the Manage page and the e-paper show it.
- Every station line carries the station's own position, `lat` and `lon` in its `station` object, when the station has a GNSS fix.
- Power saving in the LP0 station: the radio sleeps between listens while it waits for a tracker, timed to the trackers' wake preamble, and the GNSS receiver sleeps after a fix.
- The station app, a web app in `station-app/` with two pages. **Flash** installs the firmware on a ThinkNode M5 from Chrome or Edge over USB, built on ESP Web Tools, and offers one firmware, the latest build of the LP0 variant (D103). **Manage** shows a station's status, sets its time, mode and LP0 settings, and saves the stored frames as a file, over USB or Bluetooth; its Demo card runs it against a simulated LP0 station. The app carries the official Smart Parks logo and the colours of Smart Parks Protect. First built as the "web flasher" and renamed (D67). Both pages have a phone layout. Animation shows what is waiting, arriving or done, and switches off with the system's "reduce motion" setting. The Manage page follows a connected station by itself. While connected, a bar at the top names the station and shows what it is doing, also when the page scrolls. The app keeps the station's clock in step by itself and shows it with a check mark.
- The LP0 radio settings are settings on the station: region, channel span, the two discovery frequencies, spreading factor, bandwidth, coding rate and transmit power, changed with `lp0 set` or the Manage page and checked as a whole before they are kept.
- `lp0 get` returns the station's LP0 settings, the cluster key included; the Manage page shows the key hidden, with an eye and a copy button.
- The LP0 station sends at 22 dBm by default.
- Bluetooth LE as a second transport for the command protocol: off until switched on at the station (long press on button A, or `ble on`), with a four-digit code on the screen that a host must give (D87, D96).
- Firmware update over the cable: `ota begin`, `ota data`, `ota end`, with a SHA-256 check and rollback to the previous firmware. `tools/station.py update` sends an image. Not signed yet; not run on a device.
- The time from the PCF8563 clock chip at start and from GNSS; a better time is written back to the chip. The station's GNSS position in `status`.
- On-device controls: a status screen on the e-paper after the logo, button A to show it now, button B for the next mode, and the battery voltage with USB power.
- A command protocol over USB serial (`protocol/serial.md`): framed lines with a checksum, `info`, `status`, `time set`, `radio get/set`, `frames read`, `frames ack`, `diag`. A host confirms frames before the station erases them. `tools/station.py` speaks it.
- The station keeps the time a host gives it and stamps frames with it.
- The LP0 station variant, built with `sdkconfig.defaults.lp0`: the radio can transmit at a given time, behind `CONFIG_STATION_RADIO_TX_ENABLE`; the station logic is joined to the radio, the frame log and the settings; serial commands `lp0 key`, `lp0 place`, `lp0 start` and `lp0 stop`; frames of an offload carry an `lp0` object. The default firmware still holds no transmit code.
- The LP0 station's protocol logic in `components/lp0_station`: discovery, the channel switch, DATA windows with reassembly, storage before receipt, FINISH. Tested on the host through whole visits against a simulated tracker. Not yet joined to the radio.
- The LP0 handover timing and signal policy in `third_party/lp0_core`.
- A frame log in the `frames` partition: checksummed records, stored and read back before they count, safe against a power cut at any byte. Serial commands `frames` and `frames clear`.
- The LP0 codec, crypto, frame timing, profile and channel plan from the collar firmware as a portable library in `third_party/lp0_core`, with a port layer (mbedTLS on the station, our own LoRa time-on-air arithmetic) and host tests against RFC 4493 and known LoRa airtimes. Development version 6 of the protocol; not used by the firmware before M4.
- `tools/capture_station_file.py`: turns a station's serial output into a station file for Protect.
- A `pre-push` hook that refuses branches whose name ends in `-local`.
- M2 passive reception: continuous reception in two profiles (`lp1_monitor` at 868.1 MHz SF9 125 kHz, `lp0_discovery` at 869.15 MHz SF7 250 kHz), every frame with a correct CRC printed as a station line at 921600 baud, the station EUI from the base MAC, and the serial commands `radio lp1` and `radio lp0`. The radio's command set is receive-only.
- The firmware's line writer is built for the host in the tests and its lines are given to Protect's parser.
- M1 bring-up: the board component finds the PCA9557 I/O expander, switches the peripheral power and the radio power on and reads the PCB revision; the radio component resets the SX1262 and reads its status and version string over SPI. The radio is not configured and does not receive.
- The Smart Parks logo on the e-paper at start: a display component for the GDEY0154D67 panel (SSD1681), written from the datasheet. The logo is a 200 x 200 one-bit image made by `tools/make_logo_bitmap.py`.
- CI: the firmware build in the pinned ESP-IDF container, the transmit option check, the image size gate at 90 % of the application partition, and the host tests.
- The Flash page leads through its three steps: Connect asks for the USB device, the firmware choice appears once a device is picked, and only then can Flash be pressed. The installer's dialogs are readable in night mode, and both pages of the station app have more depth.
- Who was heard: the station keeps a list of the last 16 senders with their frame count, last time and signal, the `heard` command gives it, and the Manage page shows it in its own block.
- `status` gives the GNSS accuracy in metres, `accuracy_m`, in place of `hdop`.
- The Manage page sets frequencies and power on a scale with a slider, and offers reply slots and station id as choices.
- The Manage page exports an LP0 station's settings to a file, with or without the key, and imports such a file.
- The front light: a short press on button A lights the screen for 30 seconds, and the knob sets how bright (D85). The press refreshes the screen only when it is out of date (D86).
- Bluetooth without pairing: the station shows a code while Bluetooth is on, the Manage page asks for it, and three wrong codes switch Bluetooth off (D87). The link is no longer encrypted. Before, a host had to pair, which Chrome on Windows could only do through the system's settings.
- A mode chosen from a host shows on the station's screen at once.
- The blue LED blinks three times at start, blinks for every received frame, flashes every two seconds while Bluetooth waits for a host, and is steady while a host is connected (D89).
- The red LED flashes every five seconds when the station runs on a low battery (D90). Not yet tried on a device.
- First LP0 offload between two units (2026-12-11): unit A as tracker to unit B as station, recorded in `docs/hardware/thinknode-m5.md`.
- The hardware facts of the ThinkNode M5 verified on unit B: chip, flash, 8 MB PSRAM, eFuses, backup and restore, expander, radio, display, clock chip, GNSS, buttons, knob and battery.
- An LP0 tracker, a fourth mode of the LP0 station firmware (D91 to D93, D97): the M5 is a tracker itself, so a station can also be tried with a second M5, without a collar or a RangerEdge. It makes a status message (port 4) and a position from its GNSS fix (port 13), keeps them as flash log records and offloads them as LoRaWAN uplinks on port 29 under a device address and session keys of its own, set with `tracker set` or the new card on the Manage page. In this mode the device sends a DISCOVER by itself. The protocol logic is tested on the host through whole visits against the station logic.
- A menu on the device (D94): button B held opens it, button A goes to the next line, button B chooses. It holds actions (for a tracker "send now") and settings: the mode with a Cancel line, Bluetooth, GNSS always on or saving, and the LP0 transmit power. Of the settings only the Bluetooth line is confirmed on a device.
- GNSS can be set to stay awake (D95); by default it still sleeps half an hour after a fix.
- In tracker mode the Manage page shows a tracker (D97): what it is doing, its position on a small OpenStreetMap picture, and its last reports, decoded and marked as waiting or confirmed. `tracker reports` gives the last 20 messages. The demo is a whole device: it starts as a station or as a tracker, from two buttons or with `manage.html?demo=1` and `manage.html?demo=tracker`.
- An About screen in the menu (D100): the Smart Parks logo, the firmware version and www.smartparks.org.
- The GPS switch on the side of the case is followed (D102): with it off the GNSS receiver sleeps and its state is `off`. A receiver that falls silent for another reason is shown as absent (D101).
- The Manage page shows the stored data in every mode (D105): a station lists its newest stored frames with what can be read of each without its keys, and a tracker's log can be saved as a CSV file and erased. `tracker reports [count]` gives up to 120 reports and `tracker clear` erases the log.
- A guide to the device with pictures of its screens, `docs/device-guide.md` (D106). The pictures are drawn by the firmware's screen code, and a host test keeps them up to date.
- Sound for stored frames (D107): with it on, the buzzer gives a short sound for every frame the LP0 station stores. Off by default. Not run on a device.
- A log screen on the device (D116), after the offload screen: what is in flash. A tracker shows its reports by kind, with the percentage of each kind that a station confirmed, and how many wait; a station its stored frames, from how many trackers they came and how many no host has taken. Seen on both units; its numbers were not compared with a host's.
- An offload screen on the device (D110): one large number, the messages a tracker still has to offload or the frames a station holds for a host, and below it the last visit. Tried on unit A as a tracker; the station's side is not confirmed on a device.
- An identity screen on the device (D111): a tracker's device address, or in every other mode the station EUI, twice as large as other text. It shows for eight seconds at start, after the logo, and is one of the screens of button B. Tried on unit A as a tracker; the station's side is not confirmed on a device.
- The first file in Protect (2026-12-13): unit B's 77 stored frames, saved with the Manage page and uploaded to the dev server by Tim, all read and decoded, recorded in `docs/hardware/thinknode-m5.md`.
- A night's reports offloaded in one visit (2026-12-12): 30 reports from unit A to unit B, none missing, recorded in `docs/hardware/thinknode-m5.md`.
- Hot and cold GNSS fixes (D114): a search for a fix has a time limit, 200 seconds for a cold fix and 65 for a hot one, with a cold fix after four hot ones that failed or after two hours without a fix. Cold fixes that keep failing are tried less often, up to once an hour. On the battery the receiver sleeps below 3.3 V and searches again from 3.5 V. `gnss get` and `gnss set` read and change the times, the Manage page has a GNSS card for them, and the GNSS screen says how long the last fix took. On unit B a cold search ended at its time limit; a fix, a hot fix and the battery limit are not tried on a device.
- Two Bluetooth settings for a station in a remote place (D118), on the Manage page and as `ble always` and `ble code`: Bluetooth always on, shown about once a second to spare the battery, and connecting without a code. Both are off at first.

### Changed

- The status report of the LP0 tracker says what is wrong (D119): no GNSS receiver, a battery too low for GNSS, a last search without a fix, and a message the flash did not keep, each in the bit a collar uses. The byte was always 0. Not run on a device.
- An LP0 tracker that does not know the time makes no report (D120): the status report that is due waits until a host, the clock chip or GNSS gave the time. Before, such a report was stored with the seconds since the start as its time, and Protect leaves those out. Not run on a device.
- The Manage page shows less text: a card's explanations are shorter and wait behind an "i" in its header. Warnings stay in sight.
- The front light is on from the start, for 30 seconds after the first screen, so that a device switched on in the dark can be read (D117).
- The LP0 tracker keeps its log in flash, as a collar does (D115): messages survive a restart, each is marked in place once a station has confirmed it, and an offload takes the unconfirmed ones. The log holds at least 2,550 messages in the last 64 KB of the `frames` partition; a full log gives up its oldest sector. `tracker get` reports `stored=`, `capacity=` and `overwritten=` in place of `refused=`. The station's frame log is 64 KB shorter.
- A GNSS receiver that finds no fix after a start no longer searches without end: it sleeps after its search time and tries again later (D114). A tracker waits for a fix as long as the receiver's search may take, in place of three minutes.
- The Manage page lists a tracker's whole log, up to 120 reports, in place of the last 20 (D113). It reads the log again only when the tracker made a report or a station confirmed some.
- The tracker settings card of the Manage page has two parts, credentials and intervals. Each session key has its own eye and copy button, as the cluster key has; the button "Show keys" is gone.
- A short press on button B goes to the next screen: the status, the new offload screen in LP0 station and LP0 tracker mode, the GNSS screen and the new identity screen (D110 to D112). It did nothing since D94.
- The GNSS screen is one of the screens of button B and no longer a page of the menu (D112).
- A device makes itself a device address and session keys at its first start, so the LP0 tracker mode needs only the cluster key (D104).
- The Flash page offers one firmware, the latest build of the LP0 variant (D103): its second step names the version instead of offering a choice. It offered receive only as the default and the LP0 station as a test firmware.
- In the menu a press that changes nothing no longer redraws the screen.
- The e-paper no longer flashes at every change (D99): the menu, the GNSS screen, the Bluetooth code and the status use a fast update. A full refresh is left at start and, on the status screen, after 20 fast updates.
- The tracker's position interval is its GNSS fix interval (D98): it wakes the receiver for a new fix each time and reports only that fix. Before, positions between two fixes repeated the last one.
- The mode is called LP0 tracker, not test tracker, in the app, the documents and the code (D97).
- A short press on button B no longer changes the mode: the mode is chosen in the menu (D94). Every press lights the screen.
- The Bluetooth code has four digits and is shown large on the screen (D96); it had six small ones.

### Fixed

- The GNSS line of the status screen fits its row: a receiver that searches shows "searching", without the satellite count that was cut off. The GNSS screen shows the count. Not seen on a unit.
- The station app's port list offers USB serial adapters only (D121), on the Flash page and the Manage page. Before, it also offered a computer's built-in serial port, and picking it gave "Failed to initialize". Not tried in a browser with a unit.
- The device menu can switch off Bluetooth that is always on: its Bluetooth line shows "always", and choosing it switches Bluetooth and the setting off. Before, the line only opened and closed the ten minutes.
- The Bluetooth code no longer holds the screen until a host gives it: a press on button B puts it away, and ends what it stands for. Before, button B did nothing while the code showed.
- The Manage page on a phone: a label of two lines no longer pushes its field below the one beside it, the four mode buttons take two rows so that no name is cut, and the tracker EUI has the whole width.
- On the Manage page the device address, the tracker EUI and the application session key were drawn lower than other fields.
- The Manage page did not open over Bluetooth when a station held many stored frames: a long reply was cut, because commands were carried out in the Bluetooth stack's own task. They now run in a task of their own (D109).
- The tracker's status report gives firmware 8.0, the OpenCollar firmware it follows (D108). With the M5 firmware's own 0.1, Protect read its reports with the layout of a firmware before 4.0.
- A device that restarted straight into tracker mode made its first status report before its clock and battery were read: the report had time 1 and no voltage. The first report now waits 15 seconds.
- In LP0 listen mode the screen showed a wrong sender, and the list of heard senders had its address backwards: an LP0 frame carries its address after two marker bytes, low byte first.
