"""The pictures of the device's screens in `docs/device-guide.md`.

`tools/make_screen_pictures.py --check` draws every screen with the firmware's own code and
compares it with the picture in `docs/screens/`. A screen that changed without its picture
fails here: run the tool without an argument and commit the pictures.
"""

import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "make_screen_pictures.py"
GUIDE = ROOT / "docs" / "device-guide.md"


class ScreenPicturesTest(unittest.TestCase):
    def test_the_pictures_show_what_the_code_draws(self) -> None:
        result = subprocess.run([sys.executable, str(TOOL), "--check"], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_the_guide_uses_every_picture_and_no_other(self) -> None:
        guide = GUIDE.read_text(encoding="utf-8")
        pictures = sorted(path.name for path in (ROOT / "docs" / "screens").glob("*.png"))
        self.assertGreater(len(pictures), 0)
        for name in pictures:
            self.assertIn(f"screens/{name}", guide)
        self.assertEqual(guide.count("screens/"), len(pictures))


if __name__ == "__main__":
    unittest.main()
