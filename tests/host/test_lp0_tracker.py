"""The LP0 tracker, built for the host.

`components/lp0_tracker/tests/test_lp0_tracker.c` runs whole visits between the tracker logic
and the station logic of this repository: discovery, the channel switch, DATA windows with
repairs, receipts and FINISH. `test_tracker_messages.c` checks the tracker's messages, its
records and its LoRaWAN frames against the examples of the OpenCollar documentation.
`test_tracker_log.c` runs the tracker's log on a flash made of memory: confirmations that
last, a full log, a clear, and a power cut at every byte of a write.
This test builds and runs all three; the C programs report their own checks.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CORE = ROOT / "third_party" / "lp0_core"
STATION = ROOT / "components" / "lp0_station"
TRACKER = ROOT / "components" / "lp0_tracker"
FRAME_LOG = ROOT / "components" / "frame_log"


class Lp0TrackerTest(unittest.TestCase):
    def run_c_test(self, name: str, sources: list[Path]) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / name
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    # the firmware's files are kept as they are, see third_party/lp0_core/CMakeLists.txt
                    "-Wno-type-limits",
                    f"-I{CORE / 'include'}", f"-I{CORE / 'port'}", f"-I{STATION / 'include'}",
                    f"-I{TRACKER / 'include'}", f"-I{FRAME_LOG / 'include'}",
                    *(str(source) for source in sources),
                    "-o", str(program),
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(" 0 failures", result.stdout)

    def test_visits_against_the_station(self) -> None:
        self.run_c_test(
            "test_lp0_tracker",
            [
                *sorted((CORE / "src").glob("*.c")),
                CORE / "port" / "lp0_port_radio.c",
                CORE / "tests" / "lp0_port_host.c",
                STATION / "lp0_station_core.c",
                TRACKER / "lp0_tracker_core.c",
                TRACKER / "tests" / "test_lp0_tracker.c",
            ],
        )

    def test_messages_records_and_frames(self) -> None:
        self.run_c_test(
            "test_tracker_messages",
            [
                CORE / "tests" / "lp0_port_host.c",
                TRACKER / "tracker_messages.c",
                TRACKER / "tests" / "test_tracker_messages.c",
            ],
        )

    def test_the_log_in_flash(self) -> None:
        self.run_c_test(
            "test_tracker_log",
            [TRACKER / "tracker_log.c", TRACKER / "tests" / "test_tracker_log.c"],
        )


if __name__ == "__main__":
    unittest.main()
