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
| `mode` | string | The radio profile the frame was received in: `lp1` (`lp1_monitor`) or `lp0` (`lp0_discovery`, or an LP0 offload) |
| `lat`, `lon` | number | Where the station was when it received the frame, in degrees with seven decimals. Only present when the station had a GNSS fix in the last hour |

## Time

The time comes from GNSS, the clock chip or a host. Until the station has one, with `time_source` `none`, it writes the time from its uptime, so `time` and `tmst` count from 1970-01-01. Protect disbelieves times before 2024-01-01, so such a line is not mistaken for a real time.

## The `lp0` object

A frame received inside an LP0 session, and the inner frame of an LP0 STATUS, has an `lp0` object beside `rxpk` and `station`. Passive frames have none.

```json
"lp0": {"version": 6, "source_eui": "A0A1A2A3A4A5A6A7", "session": 7, "window": 2, "slot": 1}
```

| Field | Meaning |
| --- | --- |
| `version` | The LP0 protocol's own version number |
| `source_eui` | The tracker, as it named itself in discovery; for a STATUS the station that sent it. A claim: Protect confirms it against its registry and the frame's MIC |
| `session` | The session id the station gave the visit; `0` for a STATUS |
| `window`, `slot` | Where the frame sat in the offload |

The keys are those the collar firmware's station writes, and Protect's parser reads them.

## What goes into a file for Protect

In LP0 listen mode the station only observes. It sees DISCOVER and STATUS frames, which are LP0 transport frames and not LoRaWAN frames. They are exported too, with `mode` `lp0`, so timing and preamble can be studied.

Only complete inner LoRaWAN frames belong in a file uploaded to Protect. Protect's parser refuses a frame shorter than 12 bytes and reports the line as an error.

## File name

`STATIONEUI_unixseconds.jsonl`, for example `012345FFFE6789AB_1796208136.jsonl`. The EUI is the one in `gatewayEui`; the number is the Unix time the file was started.
