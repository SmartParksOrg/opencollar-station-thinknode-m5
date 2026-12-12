# Host tests

Tests that run on a computer, without a device. Python 3.11 or newer with the standard library only, and a C compiler as `cc`.

```bash
tools/fetch_protect_parser.sh
python3 -m unittest discover -s tests/host -v
```

| Test | What it proves |
| --- | --- |
| `test_station_line.py` | Lines in the format of `protocol/station-line.md` are accepted by Protect's own parser, with every field read as meant |
| `test_firmware_lines.py` | The firmware's own line writer, built for the host from `components/capture/station_line.c` with `station_line_harness.c`, writes lines that Protect's parser accepts and reads as meant |
| `test_control_line.py` | Builds and runs `components/control/tests/test_control_line.c`: the framed lines of the command protocol and their checksum |
| `test_ble_code.py` | Builds and runs `components/transfer_ble/tests/test_ble_code.c`: the Bluetooth code, the wrong tries and the closing; and `test_ble_policy.c`: when Bluetooth is on and how often it shows itself (D118) |
| `test_heard_list.py` | Builds and runs `components/heard/tests/test_heard_list.c`: the list of heard senders, its counting, order and reply lines |
| `test_station_tool.py` | `tools/station.py` against a station made of Python that loses and damages lines: frames are confirmed only once they are on disk, and an interrupted pull loses nothing |
| `test_capture_station_file.py` | The capture tool keeps the right lines, names the file as Protect expects, writes the computer's time only where the station had none, and never changes a frame |
| `test_frame_log.py` | Builds and runs `components/frame_log/tests/test_frame_log.c`: the frame log on a simulated flash, with a power cut at every byte of a write and a flipped bit |
| `test_time_formats.py` | Builds and runs `components/timekeeping/tests/test_time_formats.c`: the clock chip's registers and the GNSS RMC sentence, with a stopped clock, a missing fix and bad checksums |
| `test_gnss_policy.py` | Builds and runs `components/timekeeping/tests/test_gnss_policy.c`: hot and cold GNSS fixes, the retries, the longer waits after cold fixes that fail, and the battery limits |
| `test_screen.py` | Builds and runs `components/ui/tests/test_screen.c`: the status screen drawn with the embedded font, where the ink is, and that a changed value changes only its row |
| `test_lp0_station.py` | Builds and runs `components/lp0_station/tests/test_lp0_station.c`: whole LP0 visits against a tracker made of the same codec, with lost storage, changed bits, replays and deadlines |
| `test_lp0_tracker.py` | Builds and runs the three C tests of `components/lp0_tracker/tests/`: whole LP0 visits between the tracker and this repository's station logic over a simulated radio, with lost frames, a lost receipt, a full station and a station that goes away; and the tracker's messages, flash log records and LoRaWAN frames against the examples of the OpenCollar documentation; and the tracker's log on a simulated flash: confirmations that last, a full log, a clear, and a power cut at every byte of a write |
| `test_lp0_core.py` | Builds and runs `third_party/lp0_core/tests/test_lp0_core.c`: the CMAC against RFC 4493 and the time on air against known LoRa figures, then the ported LP0 crypto, codec, timing, profile and channel plan |
| `test_station_app_site.py` | The Flash page's manifest names the build's own parts, in order, and never covers the `nvs` partition |
| `test_screen_pictures.py` | The pictures in `docs/device-guide.md` are what the firmware's screen code draws now, and the guide uses every one of them |
| `test_logo_bitmap.py` | The embedded logo has the size and format the firmware expects, and the tool that makes it sets the right bits |
| `test_image_size.py` | The image size gate reads `partitions.csv` and fails at the limit |

`tests/web/` holds the tests of the station app, run with `node --test tests/web/*.test.mjs` (Node 20 or newer, no packages): the Manage page's protocol logic against the simulated station, with lost and damaged replies, its settings and settings file, and the order of the Flash page's steps.

`fixtures/synthetic.jsonl` is written by hand, as the example of the format. Its EUI, addresses and payloads are made up, as are the frames of the harness; no line comes from a device.
