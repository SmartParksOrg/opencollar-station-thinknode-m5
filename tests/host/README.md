# Host tests

Tests that run on a computer, without a device. Python 3.11 or newer, standard library only.

```bash
tools/fetch_protect_parser.sh
python3 -m unittest discover -s tests/host -v
```

| Test | What it proves |
| --- | --- |
| `test_station_line.py` | Lines in the format of `protocol/station-line.md` are accepted by Protect's own parser, with every field read as meant |
| `test_flasher_site.py` | The web flasher's manifest names the build's own parts, in order, and never covers the `nvs` partition |
| `test_logo_bitmap.py` | The embedded logo has the size and format the firmware expects, and the tool that makes it sets the right bits |
| `test_image_size.py` | The image size gate reads `partitions.csv` and fails at the limit |

`fixtures/synthetic.jsonl` is written by hand. Its EUI, addresses and payloads are made up; no line comes from a device. From M2 the lines under test come from the firmware's own line writer, built for the host.
