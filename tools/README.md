# Tools

| Tool | Purpose |
| --- | --- |
| `fetch_protect_parser.sh` | Fetches the station file parser of Smart Parks Protect at the pinned commit into `tests/host/.cache/`, and checks its SHA-256. Run it before the host tests |
| `check_image_size.py` | Fails when the application image is larger than 90 % of the `ota_0` partition. CI runs it after the build |
