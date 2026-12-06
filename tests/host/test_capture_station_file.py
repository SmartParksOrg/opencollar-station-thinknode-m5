"""The tool that turns a station's serial output into a station file for Protect."""

import importlib.util
import json
import sys
import tempfile
import unittest
from datetime import UTC, datetime
from pathlib import Path
from types import ModuleType

from test_station_line import load_parser

HERE = Path(__file__).resolve().parent
TOOL = HERE.parents[1] / "tools" / "capture_station_file.py"
FIXTURE = HERE / "fixtures" / "synthetic.jsonl"
NOW = datetime(2026, 12, 6, 12, 0, 0, tzinfo=UTC)
STATION_EUI = "012345FFFE6789AB"


def load_tool() -> ModuleType:
    spec = importlib.util.spec_from_file_location("capture_station_file", TOOL)
    if spec is None or spec.loader is None:
        raise ImportError(f"cannot load {TOOL}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def serial_stream() -> list[str]:
    """What a station prints: log lines, station lines, a short transport frame, noise."""
    host_line, uptime_line = FIXTURE.read_text(encoding="utf-8").splitlines()
    short = json.loads(uptime_line)
    short["rxpk"]["data"] = "AAECAwQ="
    short["rxpk"]["size"] = 5
    return [
        "ESP-ROM:esp32s3-20210327\n",
        "I (312) radio: listening: lp1_monitor, 868100000 Hz, SF9, 125 kHz\n",
        host_line + "\r\n",
        "\n",
        uptime_line + "\n",
        json.dumps(short) + "\n",
        '{"gatewayEui": "012345FFFE6789AB", "rxpk": {"data": "not base64!"}}\n',
        '{"half a line\n',
        "W (900) main: unknown command\n",
    ]


class CaptureStationFileTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.tool = load_tool()
        cls.parser = load_parser()

    def run_capture(self, **options: bool) -> tuple[Path, str, object]:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        capture = self.tool.Capture(Path(folder.name), **options)
        for raw in serial_stream():
            capture.feed(raw, NOW)
        capture.close()
        assert capture.path is not None
        return capture.path, capture.path.read_text(encoding="utf-8"), capture.counts

    def test_file_is_named_as_protect_expects(self) -> None:
        path, _, _ = self.run_capture(host_time=True, all_frames=False)
        self.assertEqual(path.name, f"{STATION_EUI}_{int(NOW.timestamp())}.jsonl")
        self.assertEqual(self.parser.station_eui_from_name(path.name), STATION_EUI)

    def test_only_station_lines_with_a_lorawan_frame_are_kept(self) -> None:
        _, text, counts = self.run_capture(host_time=True, all_frames=False)
        log = self.parser.parse_station_jsonl(text)
        self.assertEqual(log.errors, [])
        self.assertEqual(len(log.frames), 2)
        self.assertEqual((counts.written, counts.short, counts.invalid, counts.log), (2, 1, 2, 3))

    def test_a_line_without_a_clock_gets_the_computers_time(self) -> None:
        _, text, _ = self.run_capture(host_time=True, all_frames=False)
        frames = self.parser.parse_station_jsonl(text).frames
        # the first line already had a time from a host and keeps it
        self.assertEqual(frames[0].received_at, datetime(2026, 12, 2, 10, 42, 16, tzinfo=UTC))
        self.assertEqual(frames[1].received_at, NOW)
        self.assertEqual(frames[1].document["rxpk"]["tmst"], int(NOW.timestamp()))
        self.assertEqual(frames[1].document["station"]["time_source"], "host")

    def test_the_frame_is_never_changed(self) -> None:
        original = self.parser.parse_station_jsonl(FIXTURE.read_text(encoding="utf-8")).frames
        _, text, _ = self.run_capture(host_time=True, all_frames=False)
        captured = self.parser.parse_station_jsonl(text).frames
        self.assertEqual([frame.data for frame in captured], [frame.data for frame in original])

    def test_station_time_can_be_kept_and_lines_stay_byte_for_byte(self) -> None:
        _, text, _ = self.run_capture(host_time=False, all_frames=False)
        self.assertEqual(text, FIXTURE.read_text(encoding="utf-8"))

    def test_short_frames_can_be_kept_for_study(self) -> None:
        _, text, counts = self.run_capture(host_time=False, all_frames=True)
        self.assertEqual(counts.written, 3)
        self.assertEqual(len(self.parser.parse_station_jsonl(text).errors), 1)


if __name__ == "__main__":
    unittest.main()
