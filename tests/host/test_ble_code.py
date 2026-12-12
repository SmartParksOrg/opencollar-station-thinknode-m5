"""The Bluetooth code gate, built for the host.

`components/transfer_ble/tests/test_ble_code.c` checks the code, the wrong tries and the
closing. This test builds and runs it; the C program reports its own checks.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

COMPONENT = Path(__file__).resolve().parents[2] / "components" / "transfer_ble"


class BleCodeTest(unittest.TestCase):
    def test_the_c_tests_pass(self) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_ble_code"
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    f"-I{COMPONENT / 'include'}",
                    str(COMPONENT / "ble_code.c"), str(COMPONENT / "tests" / "test_ble_code.c"),
                    "-o", str(program), "-lm",
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(" 0 failures", result.stdout)

    def test_the_policy(self) -> None:
        """When Bluetooth is on, and how often it shows itself (D118)."""
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_ble_policy"
            subprocess.run(
                [
                    compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                    f"-I{COMPONENT / 'include'}",
                    str(COMPONENT / "ble_policy.c"), str(COMPONENT / "tests" / "test_ble_policy.c"),
                    "-o", str(program),
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
