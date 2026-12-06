#!/usr/bin/env python3
"""Assembles the station app: its Flash and Manage pages, the firmware and ESP Web Tools.

Usage: build_station_app.py BUILD_DIR OUT_DIR [--station-build BUILD_DIR]

BUILD_DIR is the receive-only firmware, the page's default. With --station-build the page
also offers the LP0 station variant, marked experimental: it transmits.

The firmware parts and their offsets are read from the build's own `flasher_args.json`, so
the page flashes exactly what `idf.py flash` would. The parts are flashed one by one and not
as one merged image: a merged image would overwrite the `nvs` partition between them.

ESP Web Tools (Apache-2.0) is fetched from the npm registry at a pinned version and checked
by its SHA-512; it is not copied into this repository (docs/decisions.md, D16).
"""

import argparse
import base64
import hashlib
import io
import json
import os
import re
import shutil
import sys
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PAGE = ROOT / "station-app" / "index.html"
BRAND = ROOT / "assets" / "brand"
#: The Flash page's step logic, and the Manage page with its modules.
STATION_APP_FILES = ("flash-flow.js", "manage.html", "station-protocol.js", "station-settings.js", "station-transports.js", "station-demo.js")
BRAND_FILES = ("logo-landscape.webp", "logo-landscape-white.webp")

ESP_WEB_TOOLS_VERSION = "10.5.2"
ESP_WEB_TOOLS_URL = (
    f"https://registry.npmjs.org/esp-web-tools/-/esp-web-tools-{ESP_WEB_TOOLS_VERSION}.tgz"
)
#: The `dist.integrity` of that version in the npm registry.
ESP_WEB_TOOLS_SHA512 = (
    "i5qsHv1bnrb/9gmKEN7qIaDTMOMy6OctrgFVXStrU2s79erY2Z7IKydveNk0eDhQTarfwyR4eXspOUIF6kYawg=="
)
BUNDLE_PREFIX = "package/dist/web/"

CHIP_FAMILIES: dict[str, str] = {"esp32s3": "ESP32-S3"}


def firmware_parts(
    build_dir: Path, out_dir: Path, folder: str = "firmware"
) -> tuple[str, list[dict[str, object]]]:
    """Copies the build's flash files to `out_dir/folder`; returns the chip and the parts."""
    args = json.loads((build_dir / "flasher_args.json").read_text(encoding="utf-8"))
    chip = str(args["extra_esptool_args"]["chip"])
    target = out_dir / folder
    target.mkdir(parents=True)
    parts: list[dict[str, object]] = []
    for offset, relative in sorted(args["flash_files"].items(), key=lambda item: int(item[0], 0)):
        source = build_dir / relative
        shutil.copyfile(source, target / source.name)
        parts.append({"path": f"{folder}/{source.name}", "offset": int(offset, 0)})
    if not parts:
        raise ValueError("flasher_args.json names no flash files")
    return chip, parts


def manifest(
    build_dir: Path, chip: str, parts: list[dict[str, object]], name: str = "OpenCollar station (ThinkNode M5)"
) -> dict[str, object]:
    project = json.loads((build_dir / "project_description.json").read_text(encoding="utf-8"))
    return {
        "name": name,
        "version": str(project["project_version"]),
        # Which commit the page was built from, shown in its footer. Set by CI.
        "commit": os.environ.get("GITHUB_SHA", "")[:7],
        # The user chooses: erase on a first install, keep settings and frames on an update.
        "new_install_prompt_erase": True,
        # The firmware does not speak Improv; do not wait for it after flashing.
        "new_install_improv_wait_time": 0,
        "builds": [{"chipFamily": CHIP_FAMILIES[chip], "parts": parts}],
    }


def fetch_esp_web_tools(out_dir: Path) -> None:
    """Downloads the pinned package, checks it, and unpacks its browser bundle."""
    with urllib.request.urlopen(ESP_WEB_TOOLS_URL, timeout=60) as response:
        archive = response.read()
    digest = base64.b64encode(hashlib.sha512(archive).digest()).decode("ascii")
    if digest != ESP_WEB_TOOLS_SHA512:
        raise ValueError(f"esp-web-tools {ESP_WEB_TOOLS_VERSION}: SHA-512 is {digest}, not the pinned one")
    target = out_dir / "esp-web-tools"
    target.mkdir(parents=True)
    with tarfile.open(fileobj=io.BytesIO(archive), mode="r:gz") as tar:
        for member in tar.getmembers():
            name = member.name
            if name == "package/LICENSE":
                relative = "LICENSE"
            elif name.startswith(BUNDLE_PREFIX) and member.isfile():
                relative = name[len(BUNDLE_PREFIX) :]
            else:
                continue
            if "/" in relative or relative.startswith("."):
                raise ValueError(f"unexpected file in the package: {name}")
            source = tar.extractfile(member)
            if source is None:
                raise ValueError(f"cannot read {name} from the package")
            (target / relative).write_bytes(source.read())
    if not (target / "install-button.js").is_file():
        raise ValueError("the package has no dist/web/install-button.js")


def installer_entry(install_button: str) -> str:
    """The module through which the Flash page reaches the installer's parts.

    The page asks for the USB port itself, as its step 1, and opens the installer's dialog at
    step 3. The bundle's chunks carry a hash in their names, so those names are read from
    `install-button.js`, the bundle's one stable file, which loads the same three chunks.
    """

    def chunk(pattern: str) -> str:
        match = re.search(pattern, install_button)
        if match is None:
            raise ValueError(f"install-button.js of esp-web-tools {ESP_WEB_TOOLS_VERSION} has no {pattern}")
        return match.group(1)

    dialog = chunk(r'import\("\./(install-dialog-[\w-]+\.js)"\)')
    no_port = chunk(r'import\("\./(no-port-picked-[\w-]+\.js)"\)')
    usb = chunk(r'import\("\./(index-[\w-]+\.js)"\)')
    usb_export = chunk(r'import\("\./index-[\w-]+\.js"\)\.then\(\(function\((?:\w+)\)\{return \w+\.(\w+)\}\)\)')
    if "openNoPortPickedDialog" not in install_button or "requestUsbSerialPort" not in install_button:
        raise ValueError(f"install-button.js of esp-web-tools {ESP_WEB_TOOLS_VERSION} has changed its calls")
    return (
        f"// Written by tools/build_station_app.py for ESP Web Tools {ESP_WEB_TOOLS_VERSION}.\n"
        f'export const loadInstallDialog = () => import("./esp-web-tools/{dialog}");\n'
        "export const openNoPortPicked = (retry) =>\n"
        f'  import("./esp-web-tools/{no_port}").then((module) => module.openNoPortPickedDialog(retry));\n'
        "export const requestUsbSerialPort = () =>\n"
        f'  import("./esp-web-tools/{usb}").then((module) => module.{usb_export}.requestUsbSerialPort());\n'
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("build_dir", type=Path, help="the ESP-IDF build directory")
    parser.add_argument("out_dir", type=Path, help="where the site is written; must not exist")
    parser.add_argument("--station-build", type=Path, help="the build directory of the LP0 station variant")
    args = parser.parse_args()

    if args.out_dir.exists():
        raise FileExistsError(f"{args.out_dir} exists; remove it first")
    args.out_dir.mkdir(parents=True)
    shutil.copyfile(PAGE, args.out_dir / "index.html")
    for name in STATION_APP_FILES:
        shutil.copyfile(PAGE.parent / name, args.out_dir / name)
    (args.out_dir / "brand").mkdir()
    for name in BRAND_FILES:
        shutil.copyfile(BRAND / name, args.out_dir / "brand" / name)
    chip, parts = firmware_parts(args.build_dir, args.out_dir)
    document = manifest(args.build_dir, chip, parts)
    (args.out_dir / "manifest.json").write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
    if args.station_build is not None:
        chip, station_parts = firmware_parts(args.station_build, args.out_dir, "firmware-lp0")
        station = manifest(args.station_build, chip, station_parts, "OpenCollar LP0 station (ThinkNode M5), experimental")
        (args.out_dir / "manifest-lp0.json").write_text(json.dumps(station, indent=2) + "\n", encoding="utf-8")
    fetch_esp_web_tools(args.out_dir)
    install_button = (args.out_dir / "esp-web-tools" / "install-button.js").read_text(encoding="utf-8")
    (args.out_dir / "esp-web-tools-entry.js").write_text(installer_entry(install_button), encoding="utf-8")
    print(f"station app for version {document['version']} in {args.out_dir}: {len(parts)} parts")
    return 0


if __name__ == "__main__":
    sys.exit(main())
