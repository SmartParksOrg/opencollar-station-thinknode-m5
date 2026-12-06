# Elecrow ThinkNode M5: hardware facts

The values below come from the Meshtastic board definition (commit `1f77961`, `variants/esp32s3/ELECROW-ThinkNode-M5/`). They are second-hand. Pin numbers are facts and may be used; no code is taken from Meshtastic (GPL-3.0).

Verify each row on the device in M1 and fill in the last column: the date, the unit (A or B), the PCB revision and what was measured or read. A row without an entry is not verified, and code must not rely on it silently.

Unit A stays on its original firmware until the backup and restore procedure is proven on unit B.

## Facts

| Item | Value | Verified on device |
| --- | --- | --- |
| Module | Built by Meshtastic as ESP32-S3-WROOM-1-N4: 4 MB flash, no PSRAM. Read the real chip with esptool | |
| SX1262 | NSS 17, SCK 16, MOSI 15, MISO 7, RESET 6, BUSY 5, DIO1 4, power enable 46; DIO2 as RF switch; DIO3 supplies the TCXO (3.3 V) | |
| E-paper | 1.54 inch, 200 x 200; CS 39, DC 40, RES 41, BUSY 42, SCLK 38, MOSI 45 (its own SPI pins) | |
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
| SX1262 answers on SPI | | | |
