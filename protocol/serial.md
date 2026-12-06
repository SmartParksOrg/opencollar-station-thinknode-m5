# Serial protocol

How a host reads a station over USB serial. The port is UART0 of the ESP32-S3 through the board's USB-UART bridge; the board has no native USB.

## M2: plain lines

- 921600 baud, 8 data bits, no parity, 1 stop bit. The skeleton still runs at the ESP-IDF default of 115200 baud; M2 sets the speed.
- The station prints every received frame as one station line, as defined in `station-line.md`. A station line starts with `{` and ends with `\n`.
- Log output shares the port. Every log line carries a prefix that cannot start a station line, so a host keeps the lines that start with `{` and treats the rest as log. The exact prefix is fixed in M2 and recorded here.
- The host sends nothing. There is no flow control and no acknowledgement: a line that is lost is lost. That is acceptable for M2, which studies reception; it is not acceptable for an offload.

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
