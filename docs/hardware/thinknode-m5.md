# Elecrow ThinkNode M5: hardware facts

The values below come from the Meshtastic board definition (commit `1f77961`, `variants/esp32s3/ELECROW-ThinkNode-M5/`). They are second-hand. Pin numbers are facts and may be used; no code is taken from Meshtastic (GPL-3.0).

Verify each row on the device in M1 and fill in the last column: the date, the unit (A or B), the PCB revision and what was measured or read. A row without an entry is not verified, and code must not rely on it silently.

Unit A stayed on its original firmware until the backup and restore procedure was proven on unit B. On 2026-12-11 unit A (PCB v2.0) was backed up in full, erased and flashed with this firmware; it starts and answers `info` and `status`.

## The first hour with a unit

This list was worked through on unit B on 2026-12-11. Work through it in order on a new unit, and write what you see in the results table at the end. Stop at the first step that fails; the tables of errors below say what it most likely means.

1. **Back up, before any write.** The four commands under "First actions on unit B". Check in the output: 4 MB flash, and that Secure Boot and flash encryption are off.
2. **Restore the backup once** and see the original firmware start. Only then go on.
3. **Flash the receive-only firmware** with `idf.py -p PORT flash`. It cannot transmit. The Flash page of the station app offers the LP0 variant only (D103).
4. **Read the log** at 921600 baud (`idf.py -p PORT monitor`). A good start prints the lines under "What the M1 firmware checks" and "What the M2 firmware adds".
5. **Look at the screen:** the Smart Parks logo, upright, and after a few seconds the status screen.
6. **Press the buttons:** A (">") lights the screen for 30 seconds, B ("O"), held for a second and a half, opens the menu.
7. **Talk to it:** `python3 tools/station.py PORT info`, then `time`, then `status`. The status shows the battery voltage and, outdoors after a while, a GNSS fix.
8. **Restart it** and ask `status` again: the time must still be there, from the clock chip.
9. **Hear a tracker:** with a tracker nearby, station lines appear in the log. `radio set lp0` shows the tracker's DISCOVER frames on the discovery channel.
10. **Bluetooth:** hold button A until the screen shows a code. Connect with the Manage page to `OpenCollar xxxx` and type the code.
11. **Update over the cable:** `python3 tools/station.py PORT update build/opencollar-station-thinknode-m5.bin`. The station restarts into the same version.

Only when all of this works, on a bench, with an antenna on the radio:

12. **Build and flash the LP0 station variant** (the README has the command), or update to it with `tools/station.py PORT update build-lp0/opencollar-station-thinknode-m5.bin`. This firmware transmits.
13. **Give it its key:** `python3 tools/station.py PORT send lp0 key <32 hex digits>`, or the Manage page of the station app, with the cluster key of the test tracker. The station then starts in station mode, as id 0 of 10 reply slots. With a second station nearby, give that one another id: `send lp0 place 1 10`.
14. **Let a tracker offload.** Do it once with Bluetooth off and once with it on: the station's answers must stay in their slots. The log shows the station's phases; the screen shows the frames saved.
15. **Pull the frames:** `python3 tools/station.py PORT pull captures`, and upload the file to Protect on the dev server.

## Facts

| Item | Value | Verified on device |
| --- | --- | --- |
| Module | ESP32-S3 (QFN56), revision v0.2, with 8 MB of embedded PSRAM (AP Memory, 3.3 V) and 4 MB of quad flash at 3.3 V (maker 0x46, device 0x4016). Meshtastic builds for an ESP32-S3-WROOM-1-N4, without PSRAM. The firmware does not use the PSRAM; its octal bus takes GPIO 33 to 37 | 2026-12-11, unit B, PCB v2.0: esptool `chip-id`, `flash-id` |
| SX1262 | NSS 17, SCK 16, MOSI 15, MISO 7, RESET 6, BUSY 5, DIO1 4, power enable 46; DIO2 as RF switch; DIO3 supplies the TCXO (3.3 V) | 2026-12-11, unit B, PCB v2.0: answers on SPI, status 0x2a, version string `SX1261 V2D 2D02`. Reception not yet checked against a tracker |
| E-paper | Panel GDEY0154D67, controller SSD1681, 1.54 inch, 200 x 200; CS 39, DC 40, RES 41, BUSY 42, SCLK 38, MOSI 45 (its own SPI pins) | 2026-12-11, unit B, PCB v2.0: logo and status screen upright and sharp, with the full refresh (Display Update Control 2 = 0xF7). The fast update (0xFF, display mode 2, border 0x80), same day and unit: the menu and the About screen change without the flash |
| I/O expander | PCA9557 at 0x18 on I2C bus SDA 48, SCL 47: IO4 peripheral power (must be high before radio, GNSS or display work), IO5 backlight, IO1 blue LED, IO2 LED supply, IO3 red LED, IO7 GNSS revision input. IO5 switches the supply of the front light; the knob dims it | 2026-12-11, unit B, PCB v2.0: answers at 0x18, inputs 0x94 with IO4 driven high, IO7 high. IO5 on lights the screen |
| RTC | PCF8563 at 0x51 on I2C SCL 1, SDA 2 | 2026-12-11, unit B, PCB v2.0: answers, gave the correct UTC time at start |
| GNSS | PCB v1.0: L76K; v2.0: AG3352 (IO7 high). UART on GPIO 19 and 20, swapped between revisions; v2.0 needs GPIO10 high for the 0.8 V core rail; reset GPIO13; standby or RTC interrupt GPIO11 | 2026-12-11, unit B, PCB v2.0: AG3352, heard at 115200 baud; a fix near a window, see the results. Whether the receiver keeps what it knows while its core rail is off is not measured |
| Buttons | GPIO21 and GPIO14, pull-ups required. GPIO21 is A, marked ">" on the case; GPIO14 is B, marked "O" | 2026-12-11, unit B, PCB v2.0: both work as A and B |
| Buzzer | GPIO9, driven with a square wave of 2.7 kHz: it is taken to have no oscillator of its own | Not verified |
| Battery | ADC on GPIO8 (ADC1 channel 7), divider factor 2; USB power detect GPIO12 | 2026-12-11, unit B, PCB v2.0: 4.12 V on USB, USB sensed. Not yet checked against a multimeter |
| GPS switch | A slide switch on the side, marked GPS. It is a signal, not a power switch: GPIO18 on PCB v2.0, GPIO10 on v1.0, read as an input, high when on (from the board file of the original firmware) | 2026-12-11, unit B, PCB v2.0: with the switch off the firmware reads it as off and the screen says so |
| Knob | The knob on top is a hardware power switch for the whole board, the USB bridge included, and dims the front light while IO5 is on. It has no pin to the processor, so the firmware cannot read it | 2026-12-11, unit B, PCB v2.0: off and on restarts the station; with IO5 on, turning it brightens the light |
| Console | UART0, TX 43, RX 44, through a USB-UART bridge. Native USB is not available (GPIO19/20 carry GNSS). The bridge resets the chip into download mode by DTR and RTS, without a button; Windows names it "USB Serial", or "USB-SERIAL CH340K" with WCH's driver. The bridge is a CH340K, USB maker 1A86 and product 7522 | 2026-12-11, unit B, PCB v2.0: esptool and the Flash page reach the boot loader by themselves; the log is clean at 921600 baud. The USB numbers as Windows reports them, 2026-12-13, with unit A and with unit B |

## First actions on unit B, before any write

```bash
esptool.py chip_id
esptool.py flash_id
esptool.py read_flash 0 0x400000 backup.bin
espefuse.py summary
```

Then restore the backup once to prove recovery. Keep the backup and the command output out of the repository: they hold the device's MAC address and its original firmware.

On Windows the port is `COMx`, and Espressif's standalone `esptool.exe` and `espefuse.exe` need no Python; esptool 5 writes the commands with a hyphen (`chip-id`, `read-flash 0 ALL`, `write-flash`). A Linux under WSL does not see the port, but it can start the Windows programs. Two reads of the same flash differ in a few sectors, because the original firmware starts between them and writes its own settings.

## What the M1 firmware checks

Flash the firmware on unit B after the restore is proven, and read the log at 921600 baud. The boot ROM prints its first lines at 115200, so they look garbled. A good run prints, in this order:

```text
I (...) main: opencollar-station-thinknode-m5 0.1.0-dev, receive-only build: the radio never transmits
I (...) board: I/O expander PCA9557 answers at 0x18
I (...) board: expander inputs 0x.., peripheral power reads high
I (...) board: PCB revision v1.0 (GNSS L76K)        or v2.0 (GNSS AG3352)
I (...) radio: status 0x.. (chip mode 2), version string "SX126..."
I (...) radio: SX126x answers on SPI
I (...) display: the Smart Parks logo is on the display
```

A step that fails prints an error with its reason and the firmware restarts, so the same error repeats. Copy the log lines into the results below, without the MAC address that the boot loader prints.

| Error | Likely cause |
| --- | --- |
| `no I/O expander at 0x18` | Wrong I2C pins or address |
| `peripheral power was set high but reads low` | IO4 is not the power pin, or something pulls it down |
| `BUSY stays high` | The radio has no power (GPIO46 or expander IO4), or BUSY or RESET is another pin |
| `display: ... the station continues without it` | Wrong e-paper pins or another panel; the station works without its display |
| `no SX126x in standby answers on SPI` | Wrong SPI pins; status 0x00 or 0xff means MISO is stuck |

## What the M2 firmware adds

After the lines above, at 921600 baud:

```text
I (...) capture: station EUI ................
I (...) radio: listening: lp1_monitor, 868100000 Hz, SF9, 125 kHz
{"gatewayEui": "...", "rxpk": {...}, "station": {...}}      one per received frame
I (...) main: lp1_monitor: 12 frames, 0 CRC errors, 0 header errors, 0 dropped      once a minute
```

Radio settings that every unit must confirm (D24), as unit B did with its first frame: the TCXO on DIO3 at 3.3 V, DIO2 as RF switch, and the regulator in LDO mode. No frames at all with a tracker next to the station points at one of these, or at the DIO1 pin.

## Results

| Check | Unit | Date | Result |
| --- | --- | --- | --- |
| Chip and revision | B | 2026-12-11 | ESP32-S3 (QFN56), revision v0.2 |
| Flash size | B | 2026-12-11 | 4 MB, quad, 3.3 V |
| PSRAM | B | 2026-12-11 | 8 MB embedded (AP Memory, 3.3 V); not used |
| eFuse summary (Secure Boot, flash encryption state) | B | 2026-12-11 | Secure Boot off, flash encryption off, download mode allowed |
| PCB and GNSS revision | B | 2026-12-11 | v2.0, AG3352, as the stock firmware also found |
| Backup read | B | 2026-12-11 | Read twice: the boot loader, partition table and both app partitions are equal; one sector of `nvs` and one of the stock firmware's file system differ, written by it when it started between the reads. The stock firmware is Meshtastic |
| Backup restored, original firmware works | B | 2026-12-11 | Written back with esptool and verified; the stock firmware started, with its screen and Bluetooth |
| I/O expander answers, inputs byte | B | 2026-12-11 | 0x18, inputs 0x94 |
| PCB revision as the firmware reads it, against the print on the PCB | B | 2026-12-11 | v2.0 from IO7; the PCB print not yet read |
| SX1262 answers on SPI: status byte and version string | B | 2026-12-11 | Status 0x2a (standby), `SX1261 V2D 2D02`, which the SX1262 also reports |
| Frames received in `lp1_monitor` next to a tracker; RSSI and SNR plausible | | | |
| LP0 offload between two units: one as tracker, one as station | A and B | 2026-12-11 | Unit A as LP0 tracker and unit B as LP0 station, on one desk at 22 dBm, with the default radio settings. Ten visits in an evening: DISCOVER, OFFER, SELECT, ACCEPT, the switch to the offload channel 863.125 MHz, DATA, receipt and FINISH. Each visit carried one status report as a LoRaWAN uplink on port 29 of 34 bytes; the station stored it at about -36 dBm and SNR 13 dB, and the tracker marked it confirmed. So both units transmit, and the timing of this firmware's tracker and station agrees on the air |
| Frames received in `lp0_discovery`: DISCOVER pings of a tracker | B | 2026-12-11 | A frame of a RangerEdge on firmware 8.0.4 in LP0 station mode, next to the station, was received with a good checksum: RSSI -11 dBm, SNR 14 dB. So the TCXO on DIO3, DIO2 as RF switch and DIO1 work. The screen shows the sender's LP0 address as the sender's own settings give it. DISCOVER pings of a tracker not yet tried |
| Serial at 921600 baud through the USB-UART bridge, no lost characters | B | 2026-12-11 | The log reads clean, and the Manage page works over USB. Chrome opening the port does not restart the station; a port opened with DTR and RTS low does |
| E-paper: the logo shows, upright and not mirrored, after one refresh | B | 2026-12-11 | Yes |
| Clock chip answers; a time set by `time set` is still there after a restart | B | 2026-12-11 | Yes: set by the Manage page, right after the knob was turned off and on |
| GNSS: receiver heard, at which speed; a fix outdoors; GPIO19 and 20 usable as a serial port | A and B | 2026-12-11 | AG3352 heard at 115200 baud on both. Unit B had a fix near a window, with 6 satellites, took its time from it and wrote its position into stored frames; the receiver then slept. Unit A had fixes later the same evening, told by its position reports arriving every minute |
| GNSS health in `status` and on the screen: `absent` with the GPS switch off, `searching` indoors, `fix` with a plausible satellite count outdoors, `asleep` half an hour after | B | 2026-12-11 | `searching` indoors, `asleep` after a fix. The GPS switch is a signal on GPIO18, not a power switch (D102): with it off the firmware lets the receiver sleep and shows `off`, as seen on the screen. `absent` and the screen following the switch back on at once are not confirmed |
| Radio settings changed with `lp0 set` survive a restart; a station on another setting than the tracker hears nothing, back on the same it does | | | |
| LP0 station hears every DISCOVER of a tracker with the radio sleeping between listens (count against the tracker's own log); if not, build with `CONFIG_STATION_LP0_CYCLED_LISTEN` off and note the difference | | | |
| Screen: fast update, menu and About | B | 2026-12-11 | The menu and the About screen change without the flash of a full refresh, and read clean (D99, D100). The settings in the menu, the GNSS screen and the four-digit Bluetooth code on the screen are not confirmed |
| Tracker mode: a device's own address and keys, the first report after a restart | A | 2026-12-11 | A fresh unit made itself a device address and session keys (D104) and needed only the cluster key. After a restart into tracker mode the first status report carried the right time and voltage, and was offloaded and confirmed 28 seconds after start |
| A station's stored frames across restarts and updates; the export read by Protect | B | 2026-12-11 | 38 frames stayed in the frame log over several restarts and application updates. A file of 24 of them, written as the Manage page writes it, was read by the code of Protect and Protect Go without an error; both needed to learn `lp0.version` 6 (Protect's D478) |
| A station's file in Protect on the dev server: saved with the Manage page, uploaded on the station's device page | B, with A's reports | 2026-12-13 | By Tim, as Protect's project plan records it: 77 frames of LP0 version 6, none refused, the tracker found by its address with the EUI of the lines agreeing; 115 positions and 75 status reports of unit A from 2026-12-11 20:24 to 2026-12-13 10:09 UTC. One status record had no time: made on 2026-12-11 by the firmware before the first report waited for the clock; Protect now leaves such records out (its D481) and the tracker makes none (D120). The same file twice, and Protect Go, are not recorded here |
| The tracker's status report says what is wrong (D119) | A | 2026-12-13 | One status report in unit A's log, of 17:39 UTC, has error byte `20`: the last search for a fix found none. The reports before and after have `00`. The bits for no receiver, a low battery and the flash are not seen |
| Sound from the buzzer (D107) | | | |
| An offload of a night's reports, with full frames of two fragments | A and B | 2026-12-12 | Unit A collected reports for nine hours with unit B off, and offloaded them in one visit when unit B came on: three frames of 244, 244 and 181 bytes in one window, with 11, 11 and 8 reports. Decrypted with unit A's keys: 19 status reports, one at every half hour without a gap, and 11 positions. Unit A's own counts were not noted |
| An offload after some hours away from the station | A and B | 2026-12-12 | One visit at 16:19 UTC: two full frames of 244 bytes with 11 reports each, 8 status reports and 14 positions, all decrypted with unit A's keys. Unit A's own count was not written down |
| An offload of more than one window | | | Needs more than five frames, so more than 55 reports waiting |
| Front light on at start (D117): lit from the start, off 30 s after the first screen | A, B | 2026-12-12 | Yes, seen by Tim |
| Bluetooth always on and without a code (D118): reached from a phone without a press, found within some seconds, no code asked; the settings survive a restart | B | 2026-12-12 | In part: with always on Tim reached unit B from a phone with the code, the setting stayed over a restart, and button B put the code away. The menu's Bluetooth line showed "always" and switched Bluetooth and the setting off. Not tried: connecting without a code |
| What Bluetooth always on costs on the battery, against a station with Bluetooth off | | | |
| The log screen (D116) in tracker and in station mode: its numbers agree with `tracker get` and with the stored frames a host reads | A, B | 2026-12-12 | The screens show and read well, seen by Tim; the numbers were not compared |
| Tracker log in flash (D115): reports survive switching the unit off and on, those a station confirmed stay marked and are not offloaded again, and `tracker clear` empties the log | A | 2026-12-12 | In part: a report and its confirmed mark stayed over restarts by the cable and over a firmware update. Not tried: the knob with reports waiting, and `tracker clear` |
| Current of the station: waiting for a tracker, in a visit, with GNSS asleep | | | |
| Bluetooth: visible after a long press, the code on the screen accepted, `status` answered; an LP0 offload still works while it is on | B | 2026-12-11 | Manage page from Chrome on Windows: the code is asked and accepted, the status follows, the code shows again after a disconnect, three wrong codes switch Bluetooth off. With the earlier pairing, Chrome on Windows never asked for the code; it worked only after pairing in the system's settings (D87). Not tried during an LP0 offload |
| Bluetooth with many stored frames: the Manage page opens and lists the newest stored frames (D109) | B | 2026-12-12 | With 55 stored frames, three of them of 244 bytes, the page did not open after the code, from a phone or a computer. With commands in a task of their own it opens |
| Screens of a short press on button B: offload, GNSS, identity; the identity screen at start (D110 to D112) | A | 2026-12-12 | In tracker mode Tim found them working. In station mode, on unit B, they are not confirmed yet |
| Buttons: which is A (GPIO21) and which is B (GPIO14); pressed reads low | B | 2026-12-11 | A is ">", B is "O"; both work |
| Battery voltage against a multimeter (divider 2); USB power sense | | | |
| LEDs: blue on IO1, red on IO3, their supply on IO2, each lit by a high level | B | 2026-12-11 | Both switch from the firmware. The board also lights the red LED by itself as its charging light |
| Blue LED: three blinks at start, a blink for a received frame, a flash every two seconds while Bluetooth waits, steady with a host connected | B | 2026-12-11 | The blinks at start and the three Bluetooth states are as described. The blink for a frame waits for a tracker |
| Red LED: dark on the battery by itself; flashes every five seconds below 3.5 V; the board's charging light with USB power | | | |
| Front light: off after start, on for 30 s after a short press on A, dimmed by the knob | B | 2026-12-11 | Yes; a second press restarts the 30 s; a press on a current screen does not refresh it |
| Status screen readable, 20 columns by 11 rows | B | 2026-12-11 | Readable. The GNSS line was cut off: `searching 0 sats` was too long. It says `searching` since 2026-12-13, not seen on a unit yet |
| Station app, Flash: port found, bootloader entered without a button, firmware boots | B | 2026-12-11 | Yes, on Windows with Chrome. The port picker also offers the laptop's own serial port; picking that one gives "Failed to initialize" |
| Station app, Flash: after Connect the installer opens with the picked port at step 3; also from Chrome on an Android phone with a USB cable | | | |
| GNSS search with a time limit (D114) | B | 2026-12-12 | Indoors, after a start: the search for a cold fix began, ended after 200 s without a fix, the state became `lost` and the receiver slept; `gnss get` gave one cold failure. A fix, a hot fix, the longer waits and the battery limit are not tried |
| GNSS fix times (D114): outdoors, how long the first fix after a start takes, and a fix after ten minutes of sleep, read from "Took" on the GNSS screen or `gnss get`. A fix after sleep that takes as long as the first one means the receiver loses what it knows with its core rail off | | | |
| GNSS accuracy: `accuracy_m` in `status` against the distance to a known point, under an open sky | | | |
| `heard`: an LP1 tracker in LP1 monitor mode and a tracker's offload in LP0 station mode appear with the right address or EUI, count and signal | | | |
| Station app, Manage, over USB: status, clock set, mode changed | B | 2026-12-11 | Yes, from Chrome on Windows. The station's clock was set and shown as in step; a mode chosen on the page shows on the station at once |
| LP0 station variant starts; without a key it only listens | B | 2026-12-11 | Yes: the screen shows `RX+TX`, the mode stays a passive one. Its first transmissions are in the offload row above |
| Station app, Manage: settings exported from one station and imported on the other; both then answer `lp0 get` alike | | | |
