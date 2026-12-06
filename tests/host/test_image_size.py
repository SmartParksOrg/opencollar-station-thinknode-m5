"""The image size gate in `tools/check_image_size.py`."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "check_image_size.py"
OTA_0_BYTES = 1536 * 1024


def run_gate(image_bytes: int) -> int:
    with tempfile.TemporaryDirectory() as folder:
        image = Path(folder) / "image.bin"
        image.write_bytes(b"\0" * image_bytes)
        result = subprocess.run(
            [sys.executable, str(TOOL), str(image), str(ROOT / "partitions.csv")],
            capture_output=True,
            check=False,
        )
        return result.returncode


class ImageSizeGateTest(unittest.TestCase):
    def test_image_at_the_limit_passes(self) -> None:
        self.assertEqual(run_gate(OTA_0_BYTES * 90 // 100), 0)

    def test_image_over_the_limit_fails(self) -> None:
        self.assertEqual(run_gate(OTA_0_BYTES * 90 // 100 + 1024), 1)


if __name__ == "__main__":
    unittest.main()
