#!/usr/bin/env python3
"""Turns the serial output of a station into a station file for Smart Parks Protect.

Usage: capture_station_file.py OUT_DIR [--keep-station-time] [--all-frames] [--quiet] < serial

The station prints station lines and log lines on one port (protocol/serial.md). This tool
reads that stream on standard input, keeps the station lines, and writes them to
`OUT_DIR/STATIONEUI_unixseconds.jsonl`, the name Protect expects.

- A station without a clock writes its uptime as the time. This tool then writes the
  computer's time instead and sets `time_source` to `host`. `--keep-station-time` leaves
  the lines as the station wrote them; use it when the input is an old recording.
- Frames shorter than 12 bytes are no LoRaWAN uplinks (LP0 transport frames seen in the
  `lp0` profile) and Protect refuses them. They are left out unless `--all-frames` is given.

Linux, with the station on /dev/ttyUSB0:

    stty -F /dev/ttyUSB0 921600 raw -echo
    python3 tools/capture_station_file.py captures < /dev/ttyUSB0

Stop with Ctrl-C. Captured files hold real device addresses: keep them out of the repository.
"""

import argparse
import base64
import binascii
import json
import re
import sys
from dataclasses import dataclass
from datetime import UTC, datetime
from pathlib import Path
from typing import Any, TextIO

#: Protect's parser refuses a frame shorter than this as no LoRaWAN uplink.
LORAWAN_MIN_BYTES = 12
EUI = re.compile(r"[0-9A-F]{16}")


@dataclass(slots=True)
class Counts:
    written: int = 0
    short: int = 0
    invalid: int = 0
    log: int = 0


def station_line(text: str) -> tuple[dict[str, Any], bytes] | None:
    """The document and the frame of a station line, or None when the text is not one."""
    if not text.startswith("{"):
        return None
    try:
        document = json.loads(text)
        rxpk = document["rxpk"]
        frame = base64.b64decode(rxpk["data"], validate=True)
    except (ValueError, KeyError, TypeError, binascii.Error):
        return None
    if not isinstance(document.get("gatewayEui"), str) or not EUI.fullmatch(document["gatewayEui"]):
        return None
    return document, frame


def with_host_time(document: dict[str, Any], now: datetime) -> dict[str, Any]:
    """The same line with the computer's time, when the station had no clock of its own."""
    station = document.get("station")
    if not isinstance(station, dict) or station.get("time_source") != "none":
        return document
    document["rxpk"]["time"] = now.strftime("%Y-%m-%dT%H:%M:%SZ")
    document["rxpk"]["tmst"] = int(now.timestamp())
    station["time_source"] = "host"
    return document


class Capture:
    """Writes accepted lines to one file, named after the first station heard."""

    def __init__(self, out_dir: Path, *, host_time: bool, all_frames: bool) -> None:
        self.out_dir = out_dir
        self.host_time = host_time
        self.all_frames = all_frames
        self.counts = Counts()
        self.path: Path | None = None
        self._file: TextIO | None = None

    def feed(self, raw: str, now: datetime) -> bool:
        """Take one line of the stream. True when it was written to the file."""
        text = raw.strip()
        if not text:
            return False
        if not text.startswith("{"):
            self.counts.log += 1
            return False
        parsed = station_line(text)
        if parsed is None:
            self.counts.invalid += 1
            return False
        document, frame = parsed
        if len(frame) < LORAWAN_MIN_BYTES and not self.all_frames:
            self.counts.short += 1
            return False
        # Untouched lines are written as the station wrote them, byte for byte.
        line = json.dumps(with_host_time(document, now)) if self.host_time else text
        if self._file is None:
            self.out_dir.mkdir(parents=True, exist_ok=True)
            self.path = self.out_dir / f"{document['gatewayEui']}_{int(now.timestamp())}.jsonl"
            self._file = self.path.open("x", encoding="utf-8", newline="\n")
        self._file.write(line + "\n")
        self._file.flush()
        self.counts.written += 1
        return True

    def close(self) -> None:
        if self._file is not None:
            self._file.close()
            self._file = None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("out_dir", type=Path, help="folder for the station file")
    parser.add_argument("--keep-station-time", action="store_true", help="do not write the computer's time")
    parser.add_argument("--all-frames", action="store_true", help="keep frames shorter than a LoRaWAN uplink")
    parser.add_argument("--quiet", action="store_true", help="do not show the station's log lines")
    args = parser.parse_args()

    capture = Capture(args.out_dir, host_time=not args.keep_station_time, all_frames=args.all_frames)
    stream = open(sys.stdin.fileno(), encoding="utf-8", errors="replace", newline="\n", closefd=False)
    try:
        for raw in stream:
            written = capture.feed(raw, datetime.now(UTC))
            if not written and not args.quiet and raw.strip():
                print(raw.rstrip(), file=sys.stderr)
    except KeyboardInterrupt:
        pass
    finally:
        capture.close()
    counts = capture.counts
    print(
        f"{counts.written} frames in {capture.path or 'no file'}; left out: {counts.short} short, "
        f"{counts.invalid} unreadable; {counts.log} log lines",
        file=sys.stderr,
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
