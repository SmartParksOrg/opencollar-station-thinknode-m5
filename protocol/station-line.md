# Station line format

The station exports every received frame as one line. A file of such lines is what Smart Parks Protect accepts from an offload station, so this format is a contract: Protect's `shared/shared/station_files.py` must parse it without change. CI checks that with Protect's parser, pinned by commit (`tools/fetch_protect_parser.sh`).

## Line

One JSON object per line, UTF-8, terminated by `\n`.

```json
{"gatewayEui": "012345FFFE6789AB", "rxpk": {"time": "2026-12-02T10:42:16Z", "tmst": 1796208136, "freq": 868.100000, "chan": 0, "rfch": 0, "stat": 1, "modu": "LORA", "datr": "SF9BW125", "codr": "4/5", "rssi": -108, "lsnr": -4, "size": 23, "data": "QAQDAgEAAQABAAECAwQFBgcICaq7zN0="}, "station": {"v": 1, "seq": 142, "time_source": "host", "mode": "lp1"}}
```

The example is synthetic: the EUI, the address in the frame and the payload are made up.

## Fields

| Field | Type | Meaning |
| --- | --- | --- |
| `gatewayEui` | string | The station EUI: sixteen uppercase hex digits, derived from the ESP32-S3 base MAC with `FF FE` inserted in the middle of the EUI-48 |
| `rxpk.time` | string | Reception time, ISO 8601, UTC, whole seconds, ending in `Z` |
| `rxpk.tmst` | integer | Reception time in Unix seconds. Not a gateway's microsecond counter |
| `rxpk.freq` | number | Centre frequency in MHz, six decimals |
| `rxpk.chan`, `rxpk.rfch` | integer | Always `0`: the station has one channel and one radio |
| `rxpk.stat` | integer | Always `1`: only frames with a correct CRC are exported |
| `rxpk.modu` | string | Always `"LORA"` |
| `rxpk.datr` | string | Spreading factor and bandwidth in kHz, for example `"SF9BW125"` or `"SF7BW250"` |
| `rxpk.codr` | string | Coding rate, for example `"4/5"` |
| `rxpk.rssi` | integer | RSSI of the packet in dBm, a whole number |
| `rxpk.lsnr` | integer | SNR in dB, a whole number |
| `rxpk.size` | integer | Length of the frame in bytes |
| `rxpk.data` | string | The frame exactly as received, base64 with padding |
| `station` | object | This project's own metadata, see below. Protect ignores unknown top-level keys today |

### The `station` object

| Field | Type | Meaning |
| --- | --- | --- |
| `v` | integer | Version of this object, `1` |
| `seq` | integer | Sequence number of the line, counted by the station |
| `time_source` | string | Where the time came from: `gnss`, `rtc`, `host` or `none` |
| `mode` | string | The radio profile the frame was received in: `lp1` (`lp1_monitor`) or `lp0` (`lp0_discovery`) |

## Time

M2 has no clock. With `time_source` `none` the station writes the time from its uptime, so `time` and `tmst` count from 1970-01-01. Protect disbelieves times before 2024-01-01, so such a line is not mistaken for a real time.

## The `lp0` object

Do not write an `lp0` object in M2. It belongs to frames received inside an LP0 session, with the protocol's own version number, and comes with M4.

## What goes into a file for Protect

In M2 the LP0 profile only observes. It sees DISCOVER and STATUS frames, which are LP0 transport frames and not LoRaWAN frames. They are exported too, with `mode` `lp0`, so timing and preamble can be studied.

Only complete inner LoRaWAN frames belong in a file uploaded to Protect. Protect's parser refuses a frame shorter than 12 bytes and reports the line as an error.

## File name

`STATIONEUI_unixseconds.jsonl`, for example `012345FFFE6789AB_1796208136.jsonl`. The EUI is the one in `gatewayEui`; the number is the Unix time the file was started.
