"""The firmware's own line writer against the parser of Smart Parks Protect.

`components/capture/station_line.c` uses the C library only. This test builds it for the
host with `station_line_harness.c`, runs it, and gives every line to Protect's parser,
fetched at a pinned commit by `tools/fetch_protect_parser.sh`.
"""

import json
import shutil
import subprocess
import tempfile
import unittest
from datetime import UTC, datetime
from pathlib import Path

from test_station_line import load_parser

ROOT = Path(__file__).resolve().parents[2]
CAPTURE = ROOT / "components" / "capture"
HARNESS = Path(__file__).resolve().parent / "station_line_harness.c"
STATION_EUI = "012345FFFE6789AB"


def firmware_lines() -> list[str]:
    """Build the line writer with the host compiler and return what the harness prints."""
    compiler = shutil.which("cc")
    if compiler is None:
        raise FileNotFoundError("no C compiler: the host tests need cc")
    with tempfile.TemporaryDirectory() as folder:
        program = Path(folder) / "harness"
        subprocess.run(
            [
                compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                f"-I{CAPTURE / 'include'}", str(CAPTURE / "station_line.c"), str(HARNESS),
                "-o", str(program),
            ],
            check=True,
        )  # fmt: skip
        result = subprocess.run([str(program)], capture_output=True, text=True, check=True)
    return result.stdout.splitlines(keepends=True)


class FirmwareLineTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.parser = load_parser()
        output = firmware_lines()
        cls.eui = output[0].strip()
        cls.lines = output[1:]
        cls.log = cls.parser.parse_station_jsonl("".join(cls.lines))

    def test_station_eui_has_fffe_in_the_middle(self) -> None:
        self.assertEqual(self.eui, STATION_EUI)

    def test_one_line_per_frame_each_ending_in_a_newline(self) -> None:
        self.assertEqual(len(self.lines), 6)
        for line in self.lines:
            self.assertTrue(line.endswith("\n"))
            self.assertEqual(line.count("\n"), 1)
            self.assertTrue(line.startswith("{"))

    def test_protect_accepts_every_lorawan_sized_frame(self) -> None:
        self.assertEqual([frame.line for frame in self.log.frames], [1, 2, 3, 5, 6])

    def test_protect_refuses_the_short_transport_frame(self) -> None:
        self.assertEqual([number for number, _ in self.log.errors], [4])
        self.assertIn("shorter than a LoRaWAN uplink", self.log.errors[0][1])

    def test_lp1_line_is_read_as_meant(self) -> None:
        frame = self.log.frames[0]
        self.assertEqual(frame.station_eui, STATION_EUI)
        self.assertEqual(frame.frequency_hz, 868_100_000)
        self.assertEqual(frame.data_rate, "SF9BW125")
        self.assertEqual(frame.coding_rate, "4/5")
        self.assertEqual(frame.rssi, -108)
        self.assertEqual(frame.snr, -4)
        self.assertEqual(frame.data, bytes([0x40] + [(i * 7 + 3) & 0xFF for i in range(1, 23)]))
        self.assertEqual(frame.document["rxpk"]["size"], 23)
        self.assertEqual(frame.document["station"], {"v": 1, "seq": 0, "time_source": "none", "mode": "lp1"})

    def test_time_without_a_clock_is_the_uptime(self) -> None:
        frame = self.log.frames[0]
        self.assertEqual(frame.document["rxpk"]["time"], "1970-01-01T00:02:23Z")
        self.assertEqual(frame.document["rxpk"]["tmst"], 143)
        self.assertLess(frame.received_at, datetime(2024, 1, 1, tzinfo=UTC))

    def test_lp0_line_is_read_as_meant(self) -> None:
        frame = self.log.frames[1]
        self.assertEqual(frame.frequency_hz, 869_150_000)
        self.assertEqual(frame.data_rate, "SF7BW250")
        self.assertEqual(frame.rssi, -61)
        self.assertEqual(frame.snr, 9)
        self.assertEqual(len(frame.data), 24)
        self.assertEqual(frame.document["station"]["mode"], "lp0")

    def test_longest_frame_and_a_real_time(self) -> None:
        frame = self.log.frames[2]
        self.assertEqual(len(frame.data), 255)
        self.assertEqual(frame.received_at, datetime(2026, 12, 2, 10, 42, 16, tzinfo=UTC))
        self.assertEqual(frame.document["station"]["seq"], 4294967295)
        self.assertEqual(frame.document["station"]["time_source"], "host")

    def test_lp0_object_of_a_session_frame(self) -> None:
        """Protect reads the protocol version, the tracker and the place in the session."""
        frame = self.log.frames[3]
        self.assertEqual(frame.lp0_version, 6)
        self.assertEqual(frame.source_eui, "A0A1A2A3A4A5A6A7")
        self.assertEqual((frame.session, frame.window, frame.slot), (7, 2, 1))
        self.assertEqual(len(frame.data), 23)

    def test_station_position(self) -> None:
        """Only a station with a fix writes its position; Protect reads the line all the same."""
        station = self.log.frames[4].document["station"]
        self.assertEqual((station["lat"], station["lon"]), (-33.85, -0.5))
        self.assertIn('"lat": -33.8500000, "lon": -0.5000000', self.lines[5])
        for frame in self.log.frames[:4]:
            self.assertNotIn("lat", frame.document["station"])

    def test_no_lp0_object_outside_a_session_and_the_fixed_fields(self) -> None:
        for number, line in enumerate(self.lines):
            document = json.loads(line)
            self.assertEqual("lp0" in document, number == 4)
            rxpk = document["rxpk"]
            self.assertEqual((rxpk["chan"], rxpk["rfch"], rxpk["stat"], rxpk["modu"]), (0, 0, 1, "LORA"))
            self.assertIsInstance(rxpk["rssi"], int)
            self.assertIsInstance(rxpk["lsnr"], int)

    def test_frequency_is_written_in_mhz_with_six_decimals(self) -> None:
        self.assertIn('"freq": 868.100000,', self.lines[0])
        self.assertIn('"freq": 869.150000,', self.lines[1])


if __name__ == "__main__":
    unittest.main()
