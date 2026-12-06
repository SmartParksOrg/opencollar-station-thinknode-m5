#!/usr/bin/env python3
"""Talks to a station over its serial port with the command protocol of protocol/serial.md.

Usage: station.py PORT info | status | time | pull OUT_DIR | update FIRMWARE.bin | send COMMAND...

- `info`, `status`: what the station is and how it is doing.
- `time`: give the station this computer's time.
- `pull OUT_DIR`: read every stored frame the station has not been told is safe, write them
  to `OUT_DIR/STATIONEUI_unixseconds.jsonl`, and only then confirm them to the station, which
  erases its log once everything is confirmed. Interrupted, it loses nothing: run it again.
- `update FIRMWARE.bin`: install a firmware over the cable. The file is the application image
  of a build, `build/opencollar-station-thinknode-m5.bin`. The station checks its size and
  SHA-256, restarts into it, and goes back to the old firmware if the new one does not start.
- `send`: any other command, for example `send radio set lp0`.

Linux and macOS, standard library only. On Linux the port is something like /dev/ttyUSB0.
Captured files hold real device addresses: keep them out of the repository.
"""

import argparse
import base64
import hashlib
import os
import sys
import time
from collections.abc import Callable
from pathlib import Path

BAUD = 921600
REPLY_TIMEOUT_S = 5.0
RETRIES = 3


def crc16(data: bytes) -> int:
    """CRC-16/CCITT-FALSE, as the station computes it."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def frame_line(request_id: int, text: str) -> bytes:
    body = f"#{request_id} {text}".encode()
    return body + f"*{crc16(body):04X}\n".encode()


def parse_line(raw: bytes) -> tuple[int, str] | None:
    """The id and the text of a framed line, or None for a log line or a damaged one."""
    line = raw.strip()
    if not line.startswith(b"#") or b"*" not in line:
        return None
    body, _, check = line.rpartition(b"*")
    try:
        if len(check) != 4 or int(check, 16) != crc16(body):
            return None
        head, _, text = body[1:].partition(b" ")
        return int(head), text.decode()
    except ValueError:
        return None


class Station:
    """One conversation with a station over a byte stream."""

    def __init__(self, read_line: Callable[[float], bytes | None], write: Callable[[bytes], None]) -> None:
        self._read_line = read_line
        self._write = write
        self._next_id = 1

    def request(self, text: str) -> list[str]:
        """Send a command; return its reply lines, the last one starting with ok or err.

        A request whose reply is lost or damaged is sent again. Every command of the
        protocol may be repeated without harm.
        """
        for _ in range(RETRIES):
            request_id = self._next_id
            self._next_id += 1
            self._write(frame_line(request_id, text))
            lines: list[str] = []
            deadline = time.monotonic() + REPLY_TIMEOUT_S
            while (remaining := deadline - time.monotonic()) > 0:
                raw = self._read_line(remaining)
                if raw is None:
                    break
                parsed = parse_line(raw)
                if parsed is None or parsed[0] != request_id:
                    continue  # the station's log, a live frame, or the reply to an older request
                lines.append(parsed[1])
                if parsed[1].startswith(("ok", "err")):
                    return lines
                deadline = time.monotonic() + REPLY_TIMEOUT_S
        raise TimeoutError(f"no complete reply to {text!r}")

    def ok(self, text: str) -> dict[str, str]:
        """Send a command that answers with one `ok key=value ...` line."""
        final = self.request(text)[-1]
        if not final.startswith("ok"):
            raise RuntimeError(f"{text}: {final}")
        return dict(pair.split("=", 1) for pair in final.split()[1:] if "=" in pair)

    def pull(self, out_dir: Path, now: int) -> tuple[Path | None, int]:
        """Read the unconfirmed frames into a file, then confirm them. Returns the file and the count."""
        eui = self.ok("info")["eui"]
        position = int(self.ok("status")["first_unacked"])
        lines: list[str] = []
        last = None
        while True:
            reply = self.request(f"frames read {position}")
            if not reply[-1].startswith("ok"):
                raise RuntimeError(f"frames read: {reply[-1]}")
            for line in reply[:-1]:
                _, sequence, document = line.split(" ", 2)
                lines.append(document)
                last = int(sequence)
            fields = dict(pair.split("=", 1) for pair in reply[-1].split()[1:])
            position = int(fields["next"])
            if fields["more"] != "1":
                break
        if last is None:
            return None, 0
        out_dir.mkdir(parents=True, exist_ok=True)
        path = out_dir / f"{eui}_{now}.jsonl"
        with path.open("x", encoding="utf-8", newline="\n") as file:
            file.write("".join(line + "\n" for line in lines))
            file.flush()
            os.fsync(file.fileno())
        # Only now, with the frames safely on this computer, may the station let go of them.
        self.ok(f"frames ack {last}")
        return path, len(lines)


def update(station: Station, image: bytes, progress: Callable[[int, int], None] | None = None) -> None:
    """Send a firmware image in chunks; every chunk is confirmed before the next goes out."""
    digest = hashlib.sha256(image).hexdigest()
    chunk = int(station.ok(f"ota begin {len(image)} {digest}")["chunk"])
    offset = 0
    while offset < len(image):
        piece = image[offset : offset + chunk]
        written = int(station.ok(f"ota data {offset} {base64.b64encode(piece).decode()}")["written"])
        if written != offset + len(piece):
            raise RuntimeError(f"the station has {written} bytes, not {offset + len(piece)}")
        offset = written
        if progress is not None:
            progress(offset, len(image))
    final = station.request("ota end")[-1]
    if not final.startswith("ok"):
        raise RuntimeError(f"the station refused the firmware: {final}")


def open_port(path: str) -> tuple[Callable[[float], bytes | None], Callable[[bytes], None]]:
    """The serial port as a line reader and a writer, raw, at the station's speed."""
    import select
    import termios

    descriptor = os.open(path, os.O_RDWR | os.O_NOCTTY)
    settings = termios.tcgetattr(descriptor)
    speed = getattr(termios, f"B{BAUD}")
    settings[0] = settings[1] = settings[3] = 0  # no input, output or line processing
    settings[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    settings[4] = settings[5] = speed
    termios.tcsetattr(descriptor, termios.TCSANOW, settings)
    buffer = bytearray()

    def read_line(timeout: float) -> bytes | None:
        deadline = time.monotonic() + timeout
        while b"\n" not in buffer:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([descriptor], [], [], remaining)[0]:
                return None
            buffer.extend(os.read(descriptor, 4096))
        line, _, rest = bytes(buffer).partition(b"\n")
        buffer[:] = rest
        return line

    return read_line, lambda data: os.write(descriptor, data) and None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("port", help="the station's serial port, for example /dev/ttyUSB0")
    parser.add_argument("command", choices=["info", "status", "time", "pull", "update", "send"])
    parser.add_argument("arguments", nargs="*")
    args = parser.parse_args()

    station = Station(*open_port(args.port))
    if args.command == "pull":
        if len(args.arguments) != 1:
            parser.error("pull needs a folder")
        path, count = station.pull(Path(args.arguments[0]), int(time.time()))
        print(f"{count} frames in {path}" if path else "no new frames")
    elif args.command == "update":
        if len(args.arguments) != 1:
            parser.error("update needs a firmware file")
        image = Path(args.arguments[0]).read_bytes()
        update(station, image, lambda done, total: print(f"\r{100 * done // total} %", end="", flush=True))
        print("\rinstalled; the station restarts into the new firmware")
    else:
        text = {"info": "info", "status": "status", "time": f"time set {int(time.time())}"}.get(
            args.command, " ".join(args.arguments)
        )
        for line in station.request(text):
            print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
