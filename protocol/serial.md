# Serial protocol

How a host talks to a station: over USB serial, and with the same lines over Bluetooth (see "Over Bluetooth"). The port is UART0 of the ESP32-S3 through the board's USB-UART bridge; the board has no native USB.

## Plain lines

- 921600 baud, 8 data bits, no parity, 1 stop bit. The chip's ROM boot loader prints its first lines at 115200 baud; a host ignores them.
- The station prints every received frame as one station line, as defined in `station-line.md`. A station line starts with `{` and ends with `\n`.
- Log output shares the port. A log line starts with its level letter (`E`, `W`, `I`, `D` or `V`) and a time in brackets, for example `I (1234) radio: listening`. A host keeps the lines that start with `{` and treats the rest as log.
- There is no flow control and no acknowledgement: a line that is lost is lost. That is acceptable for frames heard passively; frames of an offload are stored and read with the commands below.

## Commands

A host, or a person at a terminal, sends a line of text ended by CR, LF or both. The same lines travel over Bluetooth.

### Framed lines

A program frames its lines, so that a reply can be paired with its request and a damaged line is dropped:

```text
#<id> <text>*<CRC>
```

- `<id>` is a number the host chooses. Every reply line to a request carries the same id.
- `<CRC>` is four hex digits: CRC-16/CCITT-FALSE (polynomial 0x1021, start 0xFFFF) over everything before the `*`.
- A reply is one or more lines. The last one starts with `ok` or `err`; a `frames read` sends a `frame` line for each frame before it.
- The station does not answer a damaged line. The host sends the request again after a timeout. Every command may be repeated without harm.

A person may type a command without `#`, id and CRC. The replies then start with `> `.

```text
host     #7 frames read 40*1D0F
station  #7 frame 40 {"gatewayEui": ...}*5A21
station  #7 frame 41 {"gatewayEui": ...}*90C3
station  #7 ok count=2 next=42 more=0*77AE
```

(The CRC values in this example are for illustration.)

### The commands

| Command | Reply | Meaning |
| --- | --- | --- |
| `info` | `ok eui= fw= proto= build= pcb=` | Station EUI, firmware version, protocol version (1), `receive_only` or `lp0_station`, PCB revision |
| `status` | `ok mode= state= stored= first_unacked= next_seq= full= time= time_source= uptime= rx= crc_errors= dropped= battery_mv= usb= ble= gnss= gnss_age= sats= accuracy_m= lat= lon= fix_age= sound=` | What the station is doing and holds. `mode` is `lp1_monitor`, `lp0_discovery`, `lp0_station` or `lp0_tracker`. `state` is `listening`, or in an LP0 visit `discovered`, `linking`, `receiving` or `finishing`; for the tracker `waiting`, `discovering`, `linking`, `sending` or `finishing`. `gnss` is how the receiver is doing: `absent` (none heard on its serial lines), `off` (the GPS switch on the case is off, and the receiver sleeps), `searching`, `fix`, `asleep` (resting after a fix, to save power), `lost` (it found no fix in its search time, and rests until the next search) or `battery` (it sleeps because the battery is nearly empty); `gnss_age` is the seconds it has been so. `sats` is the number of satellites used and `accuracy_m` how far the position may be off, in whole metres, 0 when not known. It is the receiver's HDOP times five metres: a rule of thumb, not a measurement. `lat` and `lon` are degrees, `fix_age` seconds since the last fix, -1 without one |
| `time set <unix seconds>` | `ok time= time_source=host` | Give the station the time. Refused for a date before 2024, or when the station has a better clock |
| `radio get` | `ok mode= hz= sf= bw=` | What the radio listens to |
| `radio set lp1`, `radio set lp0` | `ok mode=` | Leave a station or tracker mode and listen in `lp1_monitor` (868.1 MHz, SF9, 125 kHz) or `lp0_discovery` (869.15 MHz, SF7, 250 kHz) |
| `frames read [from [count]]` | `frame <seq> <station line>` per frame, then `ok count= next= more=` | Stored frames from sequence number `from`, by default from the first one not confirmed; at most 64 at a time. With `more=1`, ask again from `next` |
| `frames ack <seq>` | `ok stored= first_unacked=` | The host safely has every frame up to and including `seq`. When that covers everything stored, the station erases its log |
| `frames clear` | `ok` | Erase the stored frames without confirming them |
| `heard` | `heard kind= id= frames= age= rssi= snr=` per sender, then `ok count=` | Who the station heard since it started, the last one first, at most 16. `kind` is `lp1_tracker` (a LoRaWAN uplink in LP1 monitor mode, `id` its device address), `lp0_sender` (an LP0 frame in LP0 listen mode, `id` the address in its header), `lp0_tracker` (a tracker whose frames the LP0 station stored, `id` its EUI) or `lp0_station` (another station whose STATUS was stored, `id` its EUI). `frames` counts its frames, `age` is the seconds since the last one, `rssi` (dBm) and `snr` (dB) are of the last one. The list is kept in memory: a restart empties it |
| `heard clear` | `ok count=0` | Empty that list. Stored frames are not touched |
| `sound on`, `sound off` | `ok sound=` | Whether the buzzer gives a short sound for every frame the LP0 station stores. Off unless switched on; kept across a restart. `status` gives it as `sound` |
| `sound test` | `ok` | One short sound now, whatever the setting |
| `gnss get` | `ok always_on= cold_s= hot_s= hot_retries= searching= kind= hot_failures= cold_failures= wait_s= battery_low= last_s= last_kind=` | The GNSS receiver's search for a fix. What it is set to: `always_on` 1 when the receiver never sleeps, `cold_s` and `hot_s` the longest search for a cold and for a hot fix in seconds, `hot_retries` the hot fixes that may fail in a row before the next one is cold. How it goes: `searching` 1 while a search runs, `kind` `hot` or `cold` for that search or the next one, the failures in a row, `wait_s` the seconds before a new search may begin after cold fixes that failed, `battery_low` 1 while the battery stops it. `last_s` is how long the last search that found a fix took, -1 for none since start, and `last_kind` was it `hot`, `cold` or `none` |
| `gnss set name=value ...` | `ok`, or `err refused` | Change `cold_s` (30 to 600), `hot_s` (10 to 300, not more than `cold_s`), `hot_retries` (0 to 10; 0 for cold fixes only) or `always_on` (0 or 1); those not named stay. Kept across a restart |
| `diag` | `ok heap_free= heap_min= reset_reason=` | For bring-up and support |

Only in the LP0 station variant (see the README):

| Command | Reply | Meaning |
| --- | --- | --- |
| `lp0 get` | `ok key= id= count= region= bounds= listen_hz= answer_hz= sf= bw= cr= power= cycled= active=` | What the station is set to: the cluster master key as 32 hex digits or `none`; its id and the number of reply slots; the radio settings of `lp0 set`; whether the radio sleeps between listens; and whether the station mode is on |
| `lp0 set name=value ...` | `ok`, or `err refused` | Change radio settings; those not named stay. `region` is the Semtech modem's region number (1 is EU868); `bounds` is 1 for offload channels inside the region's band, 0 for 863 to 923 MHz; `listen_hz` is where the station hears a DISCOVER and `answer_hz` where it answers; `sf` 5 to 12; `bw` 125, 250 or 500; `cr` 1 to 4 for 4/5 to 4/8; `power` -9 to 22 dBm. The station checks the settings as a whole with the LP0 channel plan and timing; a combination the protocol cannot use is refused and nothing changes. A station in station mode starts again with the new settings |
| `lp0 key <32 hex digits>` | `ok` | Store the cluster master key. It never goes to the station's log |
| `lp0 place <id> <count>` | `ok` | This station's id and the number of reply slots, by default 0 and 10 as in the collar firmware. The id is the slot in which the station answers a tracker: stations near each other need different ids, below the count. The count must be the same on every tracker and station |
| `lp0 start`, `radio set station` | `ok mode=lp0_station` | Start the station mode. A station that has its key and place starts in it by itself |
| `lp0 stop` | `ok mode=lp1_monitor` | Leave the station mode |

The LP0 tracker of the same variant (D91, D97): the M5 is a tracker. It uses the cluster key, the reply slots and the radio settings of `lp0 get`; a tracker sends on `listen_hz` and hears a station on `answer_hz`.

| Command | Reply | Meaning |
| --- | --- | --- |
| `tracker get` | `ok devaddr= nwkskey= appskey= eui= status_s= position_s= visit_s= active= state= queued= stored= capacity= overwritten= discovers= unanswered= complete= partial= lost= frames_confirmed= messages_confirmed= next_visit_s=` | What the tracker is set to: its device address as 8 hex digits and its two session keys as 32, which the device made itself at its first start unless the user has set his own (D104); its EUI, by default the station EUI; the seconds between status messages, between two GNSS fixes and between two looks for a station. Then what it does: whether the mode is on, its state, the messages in its log that no station has confirmed (`queued`), all messages in the log, how many the log holds before the oldest make room, the unconfirmed messages that made room since the device started, DISCOVERs sent and unanswered, visits that ended complete, partial or lost, the frames and messages a station confirmed since the device started, and the seconds until it looks for a station again, 0 when it does so now or has nothing to offload |
| `tracker set name=value ...` | `ok`, or `err refused` | Change settings; those not named stay. `devaddr`, `nwkskey`, `appskey` and `eui` in hex digits; `status_s` in seconds between status messages and `position_s` between two GNSS fixes, 0 for never: at every position interval the tracker wakes its GNSS receiver, and makes a position message when the receiver has a new fix, within the interval and the time the receiver's search may take (`gnss get`); without a fix there is no position that time, and none is asked for while the receiver waits after cold fixes that failed or the battery is low; `visit_s` at least 30. A tracker that is running goes on with the new settings |
| `tracker start`, `radio set tracker` | `ok mode=lp0_tracker`, or `err not_provisioned` | Start the tracker mode; the station mode ends. It needs the cluster key, and the end of the `frames` partition for its log: a station that filled its frame log into that end with an older firmware must have its frames taken off and cleared first, and be restarted; the device has its address and session keys from its first start. From then on the device sends a DISCOVER every `visit_s` seconds while messages wait |
| `tracker stop` | `ok mode=lp1_monitor` | Leave the tracker mode. The log stays |
| `tracker send` | `ok`, or `err not_active` | Make a status message and look for a station at once. The tracker also takes a new GNSS fix, and when it has one makes a position and looks for a station again |
| `tracker reports [count]` | `report id= port= time= confirmed= message=` per message, then `ok count=` | The tracker's log: its last messages, the newest first, 20 of them or the `count` asked for, at most 120. `id` counts up with every message and starts again only after a clear and a restart, `port` is 4 for a status and 13 for a position, `time` the Unix time it was made, `confirmed` 1 once a station has stored the frame that carried it, and `message` the 16 bytes as they would go on the air, in hex. The log is kept in flash and survives a restart; a message stays in it after it is confirmed. It holds at least 2,550 messages; when it is full, the oldest 170 make room for new ones, confirmed or not |
| `tracker clear` | `ok`, or `err busy` | Erase the tracker's log in flash, the messages that wait for a station included: those are then never offloaded. Refused during a visit |

A frame the tracker offloads is an unconfirmed LoRaWAN 1.0 uplink on port 29 under its device address: its payload is a row of flash log records, each a port, the message as it would go on the air, and the Unix time it was stored, as the OpenCollar firmware packs them. The messages are a status (port 4, `F4`) and a short position (port 13, `93`). A status carries what the M5 measures: why it last started, the battery, the chip's temperature, the uptime in whole days and the hardware version. Its errors byte has four of a collar's bits (D119): `04` no GNSS receiver, `10` the battery too low for GNSS, `20` the last search for a fix found none, `40` the flash did not keep a message. The acceleration is zero and the charging voltage 0, "not measured". A tracker that does not know the time makes no message; the status that is due is made once it does (D120).

No command makes the station transmit on LP1.

### Reading a station safely

1. `info`, for the EUI the file is named after.
2. `time set`, so frames received from now on carry a real time.
3. `status`, for `first_unacked`.
4. `frames read` from there, again while `more=1`.
5. Write the frames to a file and make sure it is on disk.
6. `frames ack` with the last sequence number read.

A host that is interrupted anywhere before step 6 has changed nothing on the station and starts again. Frames stored while the host was reading are not confirmed and stay. `tools/station.py pull` does exactly this.

Frames received passively are printed live and not stored. Stored frames are those of an LP0 offload: they are in flash before the station confirms them to the tracker.

Once a minute the station logs its counters: frames, CRC errors, header errors and frames dropped because the host did not keep up.

### Firmware update

| Command | Reply | Meaning |
| --- | --- | --- |
| `ota begin <bytes> <sha256>` | `ok written=0 chunk=384` | Start an update with the size of the application image and its SHA-256 as 64 hex digits. Erases the unused application slot, which takes some seconds |
| `ota data <offset> <base64>` | `ok written=` | The next piece, at most `chunk` bytes, at the offset the station has reached. A piece sent again after a lost reply is answered `ok` and not written twice |
| `ota end` | `ok restarting` | The station checks the size, the SHA-256, that the image is a whole application of this project, then restarts into it |
| `ota abort` | `ok` | Drop an update that was started |

The running firmware is never overwritten: the image goes into the other slot. A new firmware that does not get through its start is replaced by the previous one at the next start. The image is the application of a build, `build/opencollar-station-thinknode-m5.bin`; `tools/station.py update` sends it.

The image is not signed yet. Whoever holds the cable can install any firmware of this project, as they could with the Flash page of the station app. Signed images come with Secure Boot.

## Over Bluetooth

The same lines travel over Bluetooth LE, framed or bare, with the same replies. Only the carrier differs.

- **Service:** the Nordic UART Service, `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`. The host writes to `6E400002-...` and gets notifications on `6E400003-...`.
- **Lines:** a line may be split over several writes and several notifications; a newline ends it. A notification carries at most the connection's MTU minus 3 bytes.
- **Name:** `OpenCollar` and the last four digits of the station EUI.
- **Off by default.** Bluetooth is switched on at the station: hold button A for a second and a half, or send `ble on` over the cable. It switches itself off after ten minutes without a host; `ble on <minutes>` sets another time.
- **Always on, as a setting (D118).** With `ble always on` Bluetooth is on from the start and does not switch itself off. Outside the minutes of a press or of `ble on` the station shows itself about once a second, so a host may need a few seconds to find it, and it shows no code on its screen; a long press on button A shows the code.
- **Without a code, as a setting (D118).** With `ble code off` a host that connects may give every command at once. A host finds out with any command: a station that wants its code answers `err locked`.
- **The code:** there is no pairing, and the link is not encrypted (D87). While Bluetooth is on and no host has given it, the station shows a four-digit code on its screen, new each time Bluetooth is switched on. A host gives it with `code`, once per connection. Until then the station answers every other command with `err locked`. The third wrong code since Bluetooth was switched on switches it off.

| Command | Reply | Meaning |
| --- | --- | --- |
| `ble on [minutes]` | `ok ble=1` | Switch Bluetooth on and make the station visible, for ten minutes or the minutes given |
| `ble off` | `ok ble=0` | Switch Bluetooth off, until it is switched on again or the station restarts; a connected host is dropped |
| `ble get` | `ok ble= always= code=` | Whether Bluetooth is on now, and the two settings: `always` 1 for on from the start, `code` 0 for a station that asks no code |
| `ble always on`, `ble always off` | `ok always=` | Bluetooth on from the start and never off by itself. Switching it on starts Bluetooth; switched off, Bluetooth stops once nobody uses it. Kept across a restart; off at first |
| `ble code on`, `ble code off` | `ok code=` | Whether a host must give the code on the screen. Kept across a restart; on at first |
| `code <four digits>` | `ok`, or `err wrong_code` | Over Bluetooth only, from a host that has not given the code yet: the code on the station's screen |

## The settings file

The Manage page of the station app saves an LP0 station's settings as a file and gives them to another station. The file is JSON:

```json
{
  "type": "opencollar-station-settings",
  "version": 1,
  "exported": "2026-12-06T12:00:00Z",
  "station": "012345FFFE6789AB",
  "firmware": "0.1.0-dev",
  "lp0": {
    "key": "000102030405060708090A0B0C0D0E0F",
    "id": 0, "slots": 10,
    "region": 1, "bounds": 1, "listen_hz": 869150000, "answer_hz": 869150000,
    "sf": 7, "bw": 250, "cr": 1, "power": 22
  }
}
```

The names under `lp0` are those of `lp0 get`, with `slots` for its `count`. `key` is there only when the user asked for it, and then the file is as secret as the key. `id` and `slots` are there only when the station has a place. The key in this example is made up.

An import checks the whole file first and sends nothing when a value cannot be right. It then sends `lp0 set`, `lp0 place` and `lp0 key`, in that order: the station may refuse the radio settings as a whole, and then nothing is changed. A file without a key leaves the station's key alone.

## Still to come

| Command | Purpose |
| --- | --- |
| `live on`, `live off` | Switch the live printing of passive frames |
