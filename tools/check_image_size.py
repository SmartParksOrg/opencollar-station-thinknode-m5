#!/usr/bin/env python3
"""Image size gate: fails when the application image exceeds a share of its partition.

Usage: check_image_size.py IMAGE PARTITIONS_CSV [--partition ota_0] [--limit 90]

ESP-IDF itself fails a build whose image does not fit. This gate fails earlier, at 90 %,
so there is room left when a release needs a fix.
"""

import argparse
import sys
from pathlib import Path

UNITS: dict[str, int] = {"K": 1024, "M": 1024 * 1024}


def parse_size(text: str) -> int:
    """A size from a partition table: decimal, hexadecimal, or with a K or M suffix."""
    text = text.strip()
    if text and text[-1].upper() in UNITS:
        return int(text[:-1], 0) * UNITS[text[-1].upper()]
    return int(text, 0)


def partition_size(table: Path, name: str) -> int:
    """The size in bytes of the named partition; raises when the table has no such row."""
    for raw in table.read_text(encoding="utf-8").splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        cells = [cell.strip() for cell in line.split(",")]
        if len(cells) < 5:
            raise ValueError(f"not a partition row: {raw!r}")
        if cells[0] == name:
            return parse_size(cells[4])
    raise ValueError(f"no partition named {name!r} in {table}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("image", type=Path, help="the application image, a .bin file")
    parser.add_argument("partitions", type=Path, help="the partition table, a CSV file")
    parser.add_argument("--partition", default="ota_0", help="the partition the image goes in")
    parser.add_argument("--limit", type=float, default=90.0, help="highest allowed share in percent")
    args = parser.parse_args()

    image = args.image.stat().st_size
    partition = partition_size(args.partitions, args.partition)
    share = 100.0 * image / partition
    print(
        f"{args.image.name}: {image} bytes, {share:.1f} % of {args.partition} "
        f"({partition} bytes), limit {args.limit:.0f} %"
    )
    if share > args.limit:
        print("image size gate failed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
