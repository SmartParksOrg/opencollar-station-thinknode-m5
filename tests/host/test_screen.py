"""The status screen of the e-paper, drawn on the host.

`components/ui/tests/test_screen.c` draws the status, menu and GNSS screens with the embedded
font and checks where the ink is, and walks through the menu with its two buttons. This test builds and runs it; the C program reports its own checks.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

COMPONENT = Path(__file__).resolve().parents[2] / "components" / "ui"


class ScreenTest(unittest.TestCase):
    def test_the_c_tests_pass(self) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_screen"
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    f"-I{COMPONENT / 'include'}",
                    str(COMPONENT / "screen.c"), str(COMPONENT / "menu.c"),
                    str(COMPONENT / "tests" / "test_screen.c"),
                    "-o", str(program),
                ],
                check=True,
            )  # fmt: skip
            picture = Path(folder) / "screen.pbm"
            result = subprocess.run(
                [str(program), str(COMPONENT / "font_10x18.pbm"), str(picture)],
                capture_output=True, text=True, check=False,
            )  # fmt: skip
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn(" 0 failures", result.stdout)
            self.assertEqual(picture.stat().st_size, len(b"P4\n200 200\n") + 5000)


if __name__ == "__main__":
    unittest.main()
