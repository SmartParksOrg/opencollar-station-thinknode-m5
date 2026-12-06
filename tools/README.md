# Tools

| Tool | Purpose |
| --- | --- |
| `fetch_protect_parser.sh` | Fetches the station file parser of Smart Parks Protect at the pinned commit into `tests/host/.cache/`, and checks its SHA-256. Run it before the host tests |
| `build_flasher_site.py` | Assembles the web flasher from a build directory: the page, the firmware parts with a manifest, and ESP Web Tools at its pinned version |
| `check_image_size.py` | Fails when the application image is larger than 90 % of the `ota_0` partition. CI runs it after the build |
