"""The station line format against the parser of Smart Parks Protect.

The parser is fetched at a pinned commit by `tools/fetch_protect_parser.sh`. The lines are
synthetic and written by hand, see `fixtures/synthetic.jsonl`. `test_firmware_lines.py` tests the
lines the firmware itself writes.
"""

import importlib.util
import json
import sys
import unittest
from datetime import UTC, datetime
from pathlib import Path
from types import ModuleType

HERE = Path(__file__).resolve().parent
PARSER = HERE / ".cache" / "station_files.py"
FIXTURE = HERE / "fixtures" / "synthetic.jsonl"
STATION_EUI = "012345FFFE6789AB"


def load_parser() -> ModuleType:
    if not PARSER.is_file():
        raise FileNotFoundError(f"{PARSER} is missing: run tools/fetch_protect_parser.sh first")
    spec = importlib.util.spec_from_file_location("station_files", PARSER)
    if spec is None or spec.loader is None:
        raise ImportError(f"cannot load {PARSER}")
    module = importlib.util.module_from_spec(spec)
    # dataclasses look their module up by name while the class is built
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


class StationLineTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.parser = load_parser()
        cls.text = FIXTURE.read_text(encoding="utf-8")
        cls.log = cls.parser.parse_station_jsonl(cls.text)

    def test_every_line_is_accepted(self) -> None:
        self.assertEqual(self.log.errors, [])
        self.assertEqual(len(self.log.frames), 2)

    def test_lp1_line_is_read_as_meant(self) -> None:
        frame = self.log.frames[0]
        self.assertEqual(frame.station_eui, STATION_EUI)
        self.assertEqual(frame.received_at, datetime(2026, 12, 2, 10, 42, 16, tzinfo=UTC))
        self.assertEqual(frame.frequency_hz, 868_100_000)
        self.assertEqual(frame.data_rate, "SF9BW125")
        self.assertEqual(frame.spreading_factor, 9)
        self.assertEqual(frame.coding_rate, "4/5")
        self.assertEqual(frame.rssi, -108)
        self.assertEqual(frame.snr, -4)
        self.assertEqual(len(frame.data), 23)

    def test_lp0_line_is_read_as_meant(self) -> None:
        frame = self.log.frames[1]
        self.assertEqual(frame.frequency_hz, 869_150_000)
        self.assertEqual(frame.data_rate, "SF7BW250")
        self.assertEqual(frame.spreading_factor, 7)
        self.assertEqual(len(frame.data), 27)

    def test_time_from_uptime_is_before_2024(self) -> None:
        """With no clock the time counts from 1970, which Protect disbelieves."""
        frame = self.log.frames[1]
        self.assertEqual(frame.document["station"]["time_source"], "none")
        self.assertLess(frame.received_at, datetime(2024, 1, 1, tzinfo=UTC))

    def test_time_and_tmst_agree(self) -> None:
        for frame in self.log.frames:
            self.assertEqual(int(frame.received_at.timestamp()), frame.document["rxpk"]["tmst"])

    def test_size_is_the_length_of_the_frame(self) -> None:
        for frame in self.log.frames:
            self.assertEqual(frame.document["rxpk"]["size"], len(frame.data))

    def test_no_lp0_object_in_m2(self) -> None:
        for frame in self.log.frames:
            self.assertNotIn("lp0", frame.document)
            self.assertIsNone(frame.lp0_version)

    def test_station_object(self) -> None:
        for frame in self.log.frames:
            station = frame.document["station"]
            self.assertEqual(station["v"], 1)
            self.assertIn(station["time_source"], {"gnss", "rtc", "host", "none"})
            self.assertIn(station["mode"], {"lp1", "lp0"})

    def test_one_object_per_line(self) -> None:
        self.assertTrue(self.text.endswith("\n"))
        for line in self.text.splitlines():
            self.assertIsInstance(json.loads(line), dict)

    def test_file_name(self) -> None:
        name = f"{STATION_EUI}_1796208136.jsonl"
        self.assertEqual(self.parser.station_eui_from_name(name), STATION_EUI)

    def test_short_transport_frame_is_refused(self) -> None:
        """A frame under 12 bytes is no LoRaWAN uplink; such lines stay out of Protect files."""
        document = json.loads(self.text.splitlines()[0])
        document["rxpk"]["data"] = "AAECAwQ="
        document["rxpk"]["size"] = 5
        with self.assertRaises(ValueError):
            self.parser.parse_station_line(1, json.dumps(document))


if __name__ == "__main__":
    unittest.main()
