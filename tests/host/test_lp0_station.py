"""The LP0 station, built for the host.

`components/lp0_station/tests/test_lp0_station.c` runs whole visits against a tracker made of
the same codec: discovery, the channel switch, DATA windows, storage, receipts and FINISH.
This test builds and runs it; the C program reports its own checks.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CORE = ROOT / "third_party" / "lp0_core"
STATION = ROOT / "components" / "lp0_station"


class Lp0StationTest(unittest.TestCase):
    def test_the_c_tests_pass(self) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        sources = [
            *sorted((CORE / "src").glob("*.c")),
            CORE / "port" / "lp0_port_radio.c",
            CORE / "tests" / "lp0_port_host.c",
            STATION / "lp0_station_core.c",
            STATION / "tests" / "test_lp0_station.c",
        ]
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_lp0_station"
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    # the firmware's files are kept as they are, see third_party/lp0_core/CMakeLists.txt
                    "-Wno-type-limits",
                    f"-I{CORE / 'include'}", f"-I{CORE / 'port'}", f"-I{STATION / 'include'}",
                    *(str(source) for source in sources),
                    "-o", str(program),
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(" 0 failures", result.stdout)

    def test_the_summary_of_stored_frames(self) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        capture = ROOT / "components" / "capture"
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_stored_summary"
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    f"-I{STATION / 'include'}", f"-I{capture / 'include'}",
                    str(capture / "station_line.c"), str(STATION / "stored_summary.c"),
                    str(STATION / "tests" / "test_stored_summary.c"),
                    "-o", str(program),
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(" 0 failures", result.stdout)


if __name__ == "__main__":
    unittest.main()
