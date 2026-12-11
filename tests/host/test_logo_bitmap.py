"""The logo the firmware embeds for the e-paper, and the tool that makes it."""

import importlib.util
import struct
import sys
import unittest
import zlib
from pathlib import Path
from types import ModuleType

ROOT = Path(__file__).resolve().parents[2]
LOGO = ROOT / "components" / "display" / "logo_200x200.pbm"
SMALL_LOGO = ROOT / "components" / "ui" / "logo_100x100.pbm"
TOOL = ROOT / "tools" / "make_logo_bitmap.py"
HEADER = b"P4\n200 200\n"


def load_tool() -> ModuleType:
    spec = importlib.util.spec_from_file_location("make_logo_bitmap", TOOL)
    if spec is None or spec.loader is None:
        raise ImportError(f"cannot load {TOOL}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def grey_png(width: int, height: int, pixels: bytes) -> bytes:
    """An 8-bit grey PNG with unfiltered rows."""

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    rows = b"".join(b"\0" + pixels[y * width : (y + 1) * width] for y in range(height))
    header = struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(rows))
        + chunk(b"IEND", b"")
    )


class LogoBitmapTest(unittest.TestCase):
    def test_the_embedded_logo_is_what_the_firmware_expects(self) -> None:
        data = LOGO.read_bytes()
        self.assertTrue(data.startswith(HEADER))
        self.assertEqual(len(data), len(HEADER) + 200 * 200 // 8)

    def test_the_small_logo_of_the_about_screen_is_what_the_firmware_expects(self) -> None:
        # 100 x 100, each row of 100 pixels in 13 bytes.
        data = SMALL_LOGO.read_bytes()
        header = b"P4\n100 100\n"
        self.assertTrue(data.startswith(header))
        self.assertEqual(len(data), len(header) + 13 * 100)
        black = sum(bin(byte).count("1") for byte in data[len(header) :]) / (100 * 100)
        self.assertGreater(black, 0.05)
        self.assertLess(black, 0.40)
        # A margin of white on every side: the logo is whole.
        bits = data[len(header) :]
        self.assertEqual(sum(bits[:13]) + sum(bits[-13:]), 0)
        self.assertTrue(all(bits[13 * y] & 0x80 == 0 and bits[13 * y + 12] & 0x10 == 0 for y in range(100)))

    def test_the_embedded_logo_is_a_drawing_on_white(self) -> None:
        bits = LOGO.read_bytes()[len(HEADER) :]
        black = sum(bin(byte).count("1") for byte in bits) / (200 * 200)
        self.assertGreater(black, 0.05)
        self.assertLess(black, 0.40)

    def test_the_tool_sets_a_bit_for_a_dark_pixel(self) -> None:
        tool = load_tool()
        pixels = bytearray(b"\xff" * (200 * 200))
        pixels[0] = 0  # top left
        pixels[200 * 199 + 199] = 0  # bottom right
        pbm = tool.to_pbm(*tool.read_png(grey_png(200, 200, bytes(pixels))))
        bits = pbm[len(HEADER) :]
        self.assertEqual(bits[0], 0x80)
        self.assertEqual(bits[-1], 0x01)
        self.assertEqual(sum(bits), 0x81)

    def test_the_tool_refuses_another_size(self) -> None:
        tool = load_tool()
        with self.assertRaises(ValueError):
            tool.to_pbm(*tool.read_png(grey_png(8, 8, b"\xff" * 64)))


if __name__ == "__main__":
    unittest.main()
