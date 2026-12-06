"""The LP0 core from the collar firmware, built for the host.

`third_party/lp0_core/tests/test_lp0_core.c` checks the port against RFC 4493 and known LoRa
airtimes, and runs the ported crypto, codec, timing, profile and channel plan. This test builds and runs it; the C program reports its own checks.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

CORE = Path(__file__).resolve().parents[2] / "third_party" / "lp0_core"
SOURCES = (
    "src/lp0_crypto.c",
    "src/lp0_codec.c",
    "src/lp0_timing.c",
    "src/lp0_profile.c",
    "src/lp0_channel_plan.c",
    "port/lp0_port_radio.c",
    "tests/lp0_port_host.c",
    "tests/test_lp0_core.c",
)


class Lp0CoreTest(unittest.TestCase):
    def test_the_c_tests_pass(self) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_lp0_core"
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    # the firmware's files are kept as they are, see third_party/lp0_core/CMakeLists.txt
                    "-Wno-type-limits",
                    f"-I{CORE / 'include'}", f"-I{CORE / 'port'}",
                    *(str(CORE / source) for source in SOURCES),
                    "-o", str(program),
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(" 0 failures", result.stdout)


if __name__ == "__main__":
    unittest.main()
