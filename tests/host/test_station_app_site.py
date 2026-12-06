"""The Flash page's manifest, as `tools/build_station_app.py` writes it. No network."""

import importlib.util
import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import ModuleType

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "build_station_app.py"

FLASH_FILES: dict[str, str] = {
    "0x0": "bootloader/bootloader.bin",
    "0x10000": "station.bin",
    "0x8000": "partition_table/partition-table.bin",
    "0xd000": "ota_data_initial.bin",
}


def load_tool() -> ModuleType:
    spec = importlib.util.spec_from_file_location("build_station_app", TOOL)
    if spec is None or spec.loader is None:
        raise ImportError(f"cannot load {TOOL}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def fake_build(folder: Path) -> Path:
    """A build directory with the two JSON files of ESP-IDF and empty flash files."""
    build = folder / "build"
    for relative in FLASH_FILES.values():
        path = build / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"\xff" * 16)
    args = {"flash_files": FLASH_FILES, "extra_esptool_args": {"chip": "esp32s3"}}
    (build / "flasher_args.json").write_text(json.dumps(args), encoding="utf-8")
    project = {"project_version": "1.2.3"}
    (build / "project_description.json").write_text(json.dumps(project), encoding="utf-8")
    return build


class FlashManifestTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.tool = load_tool()
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        root = Path(cls.folder.name)
        build = fake_build(root)
        cls.out = root / "site"
        cls.out.mkdir()
        chip, parts = cls.tool.firmware_parts(build, cls.out)
        cls.manifest = cls.tool.manifest(build, chip, parts)

    def test_one_build_for_the_esp32_s3(self) -> None:
        self.assertEqual([build["chipFamily"] for build in self.manifest["builds"]], ["ESP32-S3"])

    def test_version_comes_from_the_build(self) -> None:
        self.assertEqual(self.manifest["version"], "1.2.3")

    def test_parts_are_those_of_the_build_in_flash_order(self) -> None:
        parts = self.manifest["builds"][0]["parts"]
        self.assertEqual([part["offset"] for part in parts], [0x0, 0x8000, 0xD000, 0x10000])
        for part in parts:
            self.assertTrue((self.out / part["path"]).is_file())

    def test_nothing_is_written_over_the_nvs_partition(self) -> None:
        """Parts are flashed one by one; a merged image would cover nvs at 0x9000."""
        for part in self.manifest["builds"][0]["parts"]:
            size = (self.out / part["path"]).stat().st_size
            end = part["offset"] + size
            self.assertFalse(part["offset"] < 0xD000 and end > 0x9000, part["path"])

    def test_a_second_firmware_gets_its_own_folder_and_name(self) -> None:
        """The LP0 station variant beside the default must not overwrite it."""
        build = fake_build(Path(self.folder.name) / "station")
        chip, parts = self.tool.firmware_parts(build, self.out, "firmware-lp0")
        station = self.tool.manifest(build, chip, parts, "OpenCollar LP0 station (ThinkNode M5), experimental")
        self.assertIn("experimental", station["name"])
        for part in station["builds"][0]["parts"]:
            self.assertTrue(part["path"].startswith("firmware-lp0/"))
            self.assertTrue((self.out / part["path"]).is_file())
        for part in self.manifest["builds"][0]["parts"]:
            self.assertTrue(part["path"].startswith("firmware/"))

    def test_the_user_is_asked_before_an_erase(self) -> None:
        self.assertIs(self.manifest["new_install_prompt_erase"], True)


class InstallerEntryTest(unittest.TestCase):
    """The module through which the Flash page reaches the installer's hashed chunks."""

    #: The calls of `install-button.js`, shortened, with made-up chunk names.
    BUTTON = (
        'let t;const o=()=>null!=t?t:t=import("./index-AbC_1.js").then((function(e){return e.q})),'
        'n=async t=>{import("./install-dialog-Xy-9.js");const{requestUsbSerialPort:u}=await o();'
        'import("./no-port-picked-Zz0.js").then((e=>e.openNoPortPickedDialog((()=>n(t)))))}'
    )

    def test_the_chunk_names_are_taken_from_the_install_button(self) -> None:
        entry = load_tool().installer_entry(self.BUTTON)
        self.assertIn('import("./esp-web-tools/install-dialog-Xy-9.js")', entry)
        self.assertIn('import("./esp-web-tools/no-port-picked-Zz0.js")', entry)
        self.assertIn('import("./esp-web-tools/index-AbC_1.js").then((module) => module.q.requestUsbSerialPort())', entry)

    def test_a_changed_bundle_stops_the_build(self) -> None:
        with self.assertRaises(ValueError):
            load_tool().installer_entry(self.BUTTON.replace("install-dialog-", "dialog-"))


if __name__ == "__main__":
    unittest.main()
