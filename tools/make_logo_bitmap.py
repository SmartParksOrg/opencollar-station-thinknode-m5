#!/usr/bin/env python3
"""Makes a 1-bit picture for the e-paper from a PNG: the logo, or the screen font.

Usage: make_logo_bitmap.py PNG OUT_PBM [--width 200] [--height 200]

The PNG is a rendering of `assets/brand/logo-stacked.svg` at exactly 200 x 200 pixels, dark
on white, 8 bits per channel and not interlaced. Any SVG renderer will do; see
`tools/README.md`. The result is a binary PBM (P4): one bit per pixel, 1 is black, rows
packed from the most significant bit. The firmware embeds that file as it is.

Standard library only, so this reads the PNG itself.
"""

import argparse
import struct
import sys
import zlib
from pathlib import Path

WIDTH = 200
HEIGHT = 200
#: Channels per pixel for the PNG colour types this reads: grey, RGB, grey+alpha, RGBA.
CHANNELS: dict[int, int] = {0: 1, 2: 3, 4: 2, 6: 4}
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


def read_png(data: bytes) -> tuple[int, int, int, bytes]:
    """Width, height, channels and the unfiltered rows of an 8-bit, non-interlaced PNG."""
    if not data.startswith(PNG_SIGNATURE):
        raise ValueError("not a PNG file")
    position = len(PNG_SIGNATURE)
    header: tuple[int, ...] | None = None
    compressed = bytearray()
    while position < len(data):
        length, kind = struct.unpack(">I4s", data[position : position + 8])
        body = data[position + 8 : position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            compressed += body
    if header is None:
        raise ValueError("PNG without a header")
    width, height, depth, colour, _, _, interlace = header
    if depth != 8 or colour not in CHANNELS or interlace != 0:
        raise ValueError("only 8-bit, non-interlaced grey, RGB or RGBA PNG files are read")
    channels = CHANNELS[colour]
    stride = width * channels
    raw = zlib.decompress(bytes(compressed))
    rows = bytearray()
    previous = bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        row = bytearray(raw[start + 1 : start + 1 + stride])
        unfilter(raw[start], row, previous, channels)
        rows += row
        previous = row
    return width, height, channels, bytes(rows)


def unfilter(kind: int, row: bytearray, previous: bytearray, bpp: int) -> None:
    """Undoes one PNG row filter in place."""
    for i in range(len(row)):
        left = row[i - bpp] if i >= bpp else 0
        up = previous[i]
        upper_left = previous[i - bpp] if i >= bpp else 0
        if kind == 0:
            predicted = 0
        elif kind == 1:
            predicted = left
        elif kind == 2:
            predicted = up
        elif kind == 3:
            predicted = (left + up) // 2
        elif kind == 4:
            estimate = left + up - upper_left
            distances = (abs(estimate - left), abs(estimate - up), abs(estimate - upper_left))
            predicted = (left, up, upper_left)[distances.index(min(distances))]
        else:
            raise ValueError(f"unknown PNG filter {kind}")
        row[i] = (row[i] + predicted) & 0xFF


def is_black(pixel: bytes, channels: int) -> bool:
    """A pixel is black when it is darker than middle grey, seen on white paper."""
    grey = pixel[0] if channels < 3 else (299 * pixel[0] + 587 * pixel[1] + 114 * pixel[2]) // 1000
    alpha = pixel[-1] if channels in (2, 4) else 255
    on_white = (grey * alpha + 255 * (255 - alpha)) // 255
    return on_white < 128


def to_pbm(
    width: int, height: int, channels: int, rows: bytes, *, expected: tuple[int, int] = (WIDTH, HEIGHT)
) -> bytes:
    if (width, height) != expected:
        raise ValueError(f"the PNG is {width} x {height}, not {expected[0]} x {expected[1]}")
    bits = bytearray()
    for y in range(height):
        for x0 in range(0, width, 8):
            byte = 0
            for x in range(x0, x0 + 8):
                offset = (y * width + x) * channels
                if x < width and is_black(rows[offset : offset + channels], channels):
                    byte |= 0x80 >> (x - x0)
            bits.append(byte)
    return f"P4\n{width} {height}\n".encode("ascii") + bytes(bits)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("png", type=Path)
    parser.add_argument("pbm", type=Path)
    parser.add_argument("--width", type=int, default=WIDTH)
    parser.add_argument("--height", type=int, default=HEIGHT)
    args = parser.parse_args()
    args.pbm.write_bytes(to_pbm(*read_png(args.png.read_bytes()), expected=(args.width, args.height)))
    print(f"{args.pbm}: {args.pbm.stat().st_size} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
