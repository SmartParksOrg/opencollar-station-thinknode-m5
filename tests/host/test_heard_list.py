"""The list of heard senders, built for the host.

`components/heard/tests/test_heard_list.c` checks the counting, the order and the reply
lines. This test builds and runs it; the C program reports its own checks.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

COMPONENT = Path(__file__).resolve().parents[2] / "components" / "heard"


class HeardListTest(unittest.TestCase):
    def test_the_c_tests_pass(self) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_heard_list"
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    f"-I{COMPONENT / 'include'}",
                    str(COMPONENT / "heard_list.c"), str(COMPONENT / "tests" / "test_heard_list.c"),
                    "-o", str(program), "-lm",
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(" 0 failures", result.stdout)


if __name__ == "__main__":
    unittest.main()
