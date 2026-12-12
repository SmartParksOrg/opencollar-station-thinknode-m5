#!/usr/bin/env python3
"""Makes the pictures of the device's screens for docs/device-guide.md.

Usage: make_screen_pictures.py [--check]

The pictures are drawn by the firmware's own screen code and font, built for this computer
from `components/ui/tests/draw_screens.c`, so they show what the device shows. Without an
argument the PNG files in `docs/screens/` are written again. With --check nothing is written:
the tool fails when a picture is missing or no longer what the code draws, which is how the
host tests keep the guide up to date.

Needs a C compiler as `cc`. Standard library only.
"""

from __future__ import annotations

import argparse
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
UI = ROOT / "components" / "ui"
OUT = ROOT / "docs" / "screens"
NAMES = ("status", "offload-tracker", "offload-station", "log-tracker", "log-station", "identity-tracker", "identity-station", "menu", "actions", "settings", "mode", "gnss", "about", "code")
SIZE = 200
#: Each pixel of the screen becomes a square of this many pixels, with a white edge around.
SCALE = 2
EDGE = 8


def draw(folder: Path) -> None:
    """Builds the drawing program and lets it write one PBM for each screen into `folder`."""
    compiler = shutil.which("cc")
    if compiler is None:
        raise FileNotFoundError("no C compiler: the screen pictures need cc")
    program = folder / "draw_screens"
    subprocess.run(
        [
            compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
            f"-I{UI / 'include'}",
            str(UI / "screen.c"), str(UI / "menu.c"), str(UI / "tests" / "draw_screens.c"),
            "-o", str(program),
        ],
        check=True,
    )  # fmt: skip
    subprocess.run([str(program), str(UI / "font_10x18.pbm"), str(UI / "logo_100x100.pbm"), str(folder)], check=True)


def scanlines(pbm: bytes) -> bytes:
    """The picture as the rows of a grey PNG: e-paper white, ink black, enlarged, with an edge."""
    header = f"P4\n{SIZE} {SIZE}\n".encode("ascii")
    if not pbm.startswith(header) or len(pbm) != len(header) + SIZE * SIZE // 8:
        raise ValueError("not a 200 x 200 binary PBM")
    bits = pbm[len(header) :]
    width = SIZE * SCALE + 2 * EDGE
    white = b"\x00" + b"\xff" * width
    rows = [white] * EDGE
    for y in range(SIZE):
        row = bytearray(b"\xff" * EDGE)
        for x in range(SIZE):
            ink = bits[y * (SIZE // 8) + x // 8] >> (7 - x % 8) & 1
            row += (b"\x00" if ink else b"\xff") * SCALE
        row += b"\xff" * EDGE
        rows += [b"\x00" + bytes(row)] * SCALE
    rows += [white] * EDGE
    return b"".join(rows)


def png(rows: bytes) -> bytes:
    side = SIZE * SCALE + 2 * EDGE

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    header = struct.pack(">IIBBBBB", side, side, 8, 0, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b"")


def rows_of(data: bytes) -> bytes:
    """The rows inside a PNG this tool wrote: its one IDAT chunk, unpacked."""
    position = 8
    while position < len(data):
        (length,) = struct.unpack(">I", data[position : position + 4])
        if data[position + 4 : position + 8] == b"IDAT":
            return zlib.decompress(data[position + 8 : position + 8 + length])
        position += 12 + length
    raise ValueError("no IDAT chunk")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="write nothing; fail when a picture is out of date")
    args = parser.parse_args()
    stale: list[str] = []
    with tempfile.TemporaryDirectory() as folder:
        draw(Path(folder))
        for name in NAMES:
            rows = scanlines((Path(folder) / f"{name}.pbm").read_bytes())
            target = OUT / f"{name}.png"
            if args.check:
                # The rows are compared, not the files: the same picture packs differently on another computer.
                if not target.is_file() or rows_of(target.read_bytes()) != rows:
                    stale.append(target.name)
            else:
                OUT.mkdir(parents=True, exist_ok=True)
                target.write_bytes(png(rows))
    if stale:
        print(f"out of date: {', '.join(stale)}. Run tools/make_screen_pictures.py", file=sys.stderr)
        return 1
    print(f"{len(NAMES)} screen pictures {'are up to date' if args.check else 'written'} in {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
