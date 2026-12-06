# Tools

| Tool | Purpose |
| --- | --- |
| `fetch_protect_parser.sh` | Fetches the station file parser of Smart Parks Protect at the pinned commit into `tests/host/.cache/`, and checks its SHA-256. Run it before the host tests |
| `build_station_app.py` | Assembles the station app from one or two build directories: the Flash and Manage pages, the firmware parts with their manifests, and ESP Web Tools at its pinned version |
| `make_logo_bitmap.py` | Makes `components/display/logo_200x200.pbm` from a 200 x 200 PNG of `assets/brand/logo-stacked.svg`, dark on white with a margin. Render the PNG with any SVG tool, for example a browser screenshot of the SVG at 176 pixels wide, centred on a white 200 x 200 page |
| `station.py` | Talks to a station over its serial port with the command protocol: `info`, `status`, `time`, `pull` (read the stored frames to a file, then confirm them), `update` (install a firmware), `send` |
| `capture_station_file.py` | Reads a station's serial output on standard input and writes a station file for Protect: station lines only, the computer's time where the station has no clock, frames shorter than a LoRaWAN uplink left out |
| `check_image_size.py` | Fails when the application image is larger than 90 % of the `ota_0` partition. CI runs it after the build |
