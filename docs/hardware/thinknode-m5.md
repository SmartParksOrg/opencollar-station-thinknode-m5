# Elecrow ThinkNode M5: hardware facts

The values below come from the Meshtastic board definition (commit `1f77961`, `variants/esp32s3/ELECROW-ThinkNode-M5/`). They are second-hand. Pin numbers are facts and may be used; no code is taken from Meshtastic (GPL-3.0).

Verify each row on the device in M1 and fill in the last column: the date, the unit (A or B), the PCB revision and what was measured or read. A row without an entry is not verified, and code must not rely on it silently.

Unit A stays on its original firmware until the backup and restore procedure is proven on unit B.

## The first hour with a unit

Nothing in this firmware has run on a ThinkNode M5. Work through this list in order on unit B, and write what you see in the results table at the end. Stop at the first step that fails; the tables of errors below say what it most likely means.

1. **Back up, before any write.** The four commands under "First actions on unit B". Check in the output: 4 MB flash, and that Secure Boot and flash encryption are off.
2. **Restore the backup once** and see the original firmware start. Only then go on.
3. **Flash the receive-only firmware**, with the Flash page of the station app or `idf.py -p PORT flash`. It cannot transmit.
4. **Read the log** at 921600 baud (`idf.py -p PORT monitor`). A good start prints the lines under "What the M1 firmware checks" and "What the M2 firmware adds".
5. **Look at the screen:** the Smart Parks logo, upright, and after a few seconds the status screen.
6. **Press the buttons:** A refreshes the screen, B changes the mode. Note which is which.
7. **Talk to it:** `python3 tools/station.py PORT info`, then `time`, then `status`. The status shows the battery voltage and, outdoors after a while, a GNSS fix.
8. **Restart it** and ask `status` again: the time must still be there, from the clock chip.
9. **Hear a tracker:** with a tracker nearby, station lines appear in the log. `radio set lp0` shows the tracker's DISCOVER frames on the discovery channel.
10. **Bluetooth:** hold button A until the screen shows `BT`. Connect from a phone or computer to `OpenCollar xxxx`, type the code from the screen, and send `status` to the serial-like service.
11. **Update over the cable:** `python3 tools/station.py PORT update build/opencollar-station-thinknode-m5.bin`. The station restarts into the same version.

Only when all of this works, on a bench, with an antenna on the radio:

12. **Build and flash the LP0 station variant** (the README has the command), or update to it with `tools/station.py PORT update build-lp0/opencollar-station-thinknode-m5.bin`. This firmware transmits.
13. **Give it its key:** `python3 tools/station.py PORT send lp0 key <32 hex digits>`, or the Manage page of the station app, with the cluster key of the test tracker. The station then starts in station mode, as id 0 of 10 reply slots. With a second station nearby, give that one another id: `send lp0 place 1 10`.
14. **Let a tracker offload.** Do it once with Bluetooth off and once with it on: the station's answers must stay in their slots. The log shows the station's phases; the screen shows the frames saved.
15. **Pull the frames:** `python3 tools/station.py PORT pull captures`, and upload the file to Protect on the dev server.

## Facts

| Item | Value | Verified on device |
| --- | --- | --- |
| Module | Built by Meshtastic as ESP32-S3-WROOM-1-N4: 4 MB flash, no PSRAM. Read the real chip with esptool | |
| SX1262 | NSS 17, SCK 16, MOSI 15, MISO 7, RESET 6, BUSY 5, DIO1 4, power enable 46; DIO2 as RF switch; DIO3 supplies the TCXO (3.3 V) | |
| E-paper | Panel GDEY0154D67, controller SSD1681, 1.54 inch, 200 x 200; CS 39, DC 40, RES 41, BUSY 42, SCLK 38, MOSI 45 (its own SPI pins) | |
| I/O expander | PCA9557 at 0x18 on I2C bus SDA 48, SCL 47: IO4 peripheral power (must be high before radio, GNSS or display work), IO5 backlight, IO1 blue LED, IO2 LED supply, IO3 red LED, IO7 GNSS revision input | |
| RTC | PCF8563 at 0x51 on I2C SCL 1, SDA 2 | |
| GNSS | PCB v1.0: L76K; v2.0: AG3352 (IO7 high). UART on GPIO 19 and 20, swapped between revisions; v2.0 needs GPIO10 high for the 0.8 V core rail; reset GPIO13; standby or RTC interrupt GPIO11 | |
| Buttons | GPIO21 and GPIO14, pull-ups required | |
| Buzzer | GPIO9 | |
| Battery | ADC on GPIO8 (ADC1 channel 7), divider factor 2; USB power detect GPIO12 | |
| Console | UART0, TX 43, RX 44, through a USB-UART bridge. Native USB is not available (GPIO19/20 carry GNSS) | |

## First actions on unit B, before any write

```bash
esptool.py chip_id
esptool.py flash_id
esptool.py read_flash 0 0x400000 backup.bin
espefuse.py summary
```

Then restore the backup once to prove recovery. Keep the backup and the command output out of the repository: they hold the device's MAC address and its original firmware.

## What the M1 firmware checks

Flash the firmware on unit B after the restore is proven, and read the log at 115200 baud. A good run prints, in this order:

```text
I (...) main: opencollar-station-thinknode-m5 0.1.0-dev, M1 bring-up: the radio does not receive or transmit
I (...) board: I/O expander PCA9557 answers at 0x18
I (...) board: expander inputs 0x.., peripheral power reads high
I (...) board: PCB revision v1.0 (GNSS L76K)        or v2.0 (GNSS AG3352)
I (...) radio: status 0x.. (chip mode 2), version string "SX126..."
I (...) radio: SX126x answers on SPI, in standby; the radio is not configured and does not receive yet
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

Radio settings that the first unit must confirm (D24): the TCXO on DIO3 at 3.3 V, DIO2 as RF switch, and the regulator in LDO mode. No frames at all with a tracker next to the station points at one of these, or at the DIO1 pin.

## Results

| Check | Unit | Date | Result |
| --- | --- | --- | --- |
| Chip and revision | | | |
| Flash size | | | |
| PSRAM | | | |
| eFuse summary (Secure Boot, flash encryption state) | | | |
| PCB and GNSS revision | | | |
| Backup read | | | |
| Backup restored, original firmware works | | | |
| I/O expander answers, inputs byte | | | |
| PCB revision as the firmware reads it, against the print on the PCB | | | |
| SX1262 answers on SPI: status byte and version string | | | |
| Frames received in `lp1_monitor` next to a tracker; RSSI and SNR plausible | | | |
| Frames received in `lp0_discovery`: DISCOVER pings of a tracker | | | |
| Serial at 921600 baud through the USB-UART bridge, no lost characters | | | |
| E-paper: the logo shows, upright and not mirrored, after one refresh | | | |
| Clock chip answers; a time set by `time set` is still there after a restart | | | |
| GNSS: receiver heard, at which speed; a fix outdoors; GPIO19 and 20 usable as a serial port | | | |
| GNSS health in `status` and on the screen: `absent` with the GPS switch off, `searching` indoors, `fix` with a plausible satellite count outdoors, `asleep` half an hour after | | | |
| Radio settings changed with `lp0 set` survive a restart; a station on another setting than the tracker hears nothing, back on the same it does | | | |
| LP0 station hears every DISCOVER of a tracker with the radio sleeping between listens (count against the tracker's own log); if not, build with `CONFIG_STATION_LP0_CYCLED_LISTEN` off and note the difference | | | |
| Current of the station: waiting for a tracker, in a visit, with GNSS asleep | | | |
| Bluetooth: visible after a long press, pairing with the code, `status` answered; an LP0 offload still works while it is on | | | |
| Buttons: which is A (GPIO21) and which is B (GPIO14); pressed reads low | | | |
| Battery voltage against a multimeter (divider 2); USB power sense | | | |
| Status screen readable, 20 columns by 11 rows | | | |
| Station app, Flash: port found, bootloader entered without a button, firmware boots | | | |
| Station app, Flash: after Connect the installer opens with the picked port at step 3; also from Chrome on an Android phone with a USB cable | | | |
| GNSS accuracy: `accuracy_m` in `status` against the distance to a known point, under an open sky | | | |
| `heard`: an LP1 tracker in LP1 monitor mode and a tracker's offload in LP0 station mode appear with the right address or EUI, count and signal | | | |
| Station app, Manage: settings exported from one station and imported on the other; both then answer `lp0 get` alike | | | |
