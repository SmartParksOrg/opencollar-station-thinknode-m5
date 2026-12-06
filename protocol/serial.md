# Serial protocol

How a host reads a station over USB serial. The port is UART0 of the ESP32-S3 through the board's USB-UART bridge; the board has no native USB.

## M2: plain lines

- 921600 baud, 8 data bits, no parity, 1 stop bit. The chip's ROM boot loader prints its first lines at 115200 baud; a host ignores them.
- The station prints every received frame as one station line, as defined in `station-line.md`. A station line starts with `{` and ends with `\n`.
- Log output shares the port. A log line starts with its level letter (`E`, `W`, `I`, `D` or `V`) and a time in brackets, for example `I (1234) radio: listening`. A host keeps the lines that start with `{` and treats the rest as log.
- There is no flow control and no acknowledgement: a line that is lost is lost. That is acceptable for M2, which studies reception; it is not acceptable for an offload.

### Commands in M2

The host may send a line of text, ended by CR, LF or both.

| Line | Effect |
| --- | --- |
| `radio lp1` | Listen in the `lp1_monitor` profile: 868.1 MHz, SF9, 125 kHz. The profile at start |
| `radio lp0` | Listen in the `lp0_discovery` profile: 869.15 MHz, SF7, 250 kHz |

| `frames` | Print every frame stored in flash, as station lines, between the log lines `frames: N stored` and `frames: end` |
| `frames clear` | Erase the stored frames, after the host has kept them. Sequence numbers go on |

The station answers `radio` in the log with a `listening:` line. An unknown line gives a warning in the log. No command makes the station transmit.

### Commands of the LP0 station variant

Only in a firmware built with the transmit option (see the README).

| Line | Effect |
| --- | --- |
| `lp0 key <32 hex digits>` | Store the cluster master key. The station never prints it back |
| `lp0 place <id> <count>` | This station's id and the number of stations in the cluster; the id is below the count, and the count is what the trackers are set to |
| `lp0 start` | Start the station mode now. A station that has its key and place starts in it by itself |
| `lp0 stop` | Leave the station mode and listen in `lp1_monitor` |

In station mode the log shows each change of the station's phase, and every frame of an offload is printed as a station line after it is stored.

Frames received passively are printed live and not stored. Stored frames are those of an LP0 offload (M4): they are in flash before the station confirms them to the tracker, and stay there until `frames clear`.

Once a minute the station logs its counters: frames, CRC errors, header errors and frames dropped because the host did not keep up.

## Later: a framed command set

From M5 and M6 the station keeps frames in flash and a host reads them reliably. The plain lines are then replaced, or joined, by framed requests and replies with a length and a checksum. The planned commands:

| Command | Purpose |
| --- | --- |
| `info` | Station EUI, firmware version, hardware revision, protocol version |
| `status` | Counts, storage use, battery, time source, current radio profile |
| `radio get`, `radio set` | Read or change the radio profile and its parameters |
| `frames read` | Read stored frames from a position, resumable |
| `frames ack` | Tell the station which frames the host has safely stored |
| `time set` | Give the station the host's time (`time_source` `host`) |
| `live` | Stream frames as they are received |
| `diag` | Diagnostics for bring-up and support |
| `ota` | Firmware update, signed (M7) |

The framing, the numbering and the error replies are designed when the milestone starts, and recorded in `docs/decisions.md`. No command will make the station transmit on LP1.
