"""The clock chip and GNSS formats, built for the host.

`components/timekeeping/tests/test_time_formats.c` checks the PCF8563 registers and the
NMEA RMC sentence. This test builds and runs it; the C program reports its own checks.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

COMPONENT = Path(__file__).resolve().parents[2] / "components" / "timekeeping"


class TimeFormatsTest(unittest.TestCase):
    def test_the_c_tests_pass(self) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_time_formats"
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    f"-I{COMPONENT / 'include'}",
                    str(COMPONENT / "time_formats.c"), str(COMPONENT / "tests" / "test_time_formats.c"),
                    "-o", str(program), "-lm",
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(" 0 failures", result.stdout)


if __name__ == "__main__":
    unittest.main()
