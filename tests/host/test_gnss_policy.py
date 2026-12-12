"""The GNSS fix policy, built for the host.

`components/timekeeping/tests/test_gnss_policy.c` checks hot and cold fixes, their retries, the
waits and the battery. This test builds and runs it; the C program reports its own checks.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

COMPONENT = Path(__file__).resolve().parents[2] / "components" / "timekeeping"


class GnssPolicyTest(unittest.TestCase):
    def test_the_c_tests_pass(self) -> None:
        compiler = shutil.which("cc")
        if compiler is None:
            raise FileNotFoundError("no C compiler: the host tests need cc")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test_gnss_policy"
            subprocess.run(
                [
                    compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                    f"-I{COMPONENT / 'include'}",
                    str(COMPONENT / "gnss_policy.c"), str(COMPONENT / "tests" / "test_gnss_policy.c"),
                    "-o", str(program), "-lm",
                ],
                check=True,
            )  # fmt: skip
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(" 0 failures", result.stdout)


if __name__ == "__main__":
    unittest.main()
