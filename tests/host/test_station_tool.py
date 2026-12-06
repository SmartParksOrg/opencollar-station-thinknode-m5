"""The host tool `tools/station.py` against a station made of Python.

The fake station speaks the command protocol of `protocol/serial.md` and can lose or damage
lines, so the tool's retries and its rule "confirm only what is safely on disk" are tested.
"""

import base64
import hashlib
import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path
from types import ModuleType

from test_station_line import load_parser

HERE = Path(__file__).resolve().parent
TOOL = HERE.parents[1] / "tools" / "station.py"
FIXTURE = HERE / "fixtures" / "synthetic.jsonl"
EUI = "012345FFFE6789AB"


def load_tool() -> ModuleType:
    spec = importlib.util.spec_from_file_location("station_tool", TOOL)
    if spec is None or spec.loader is None:
        raise ImportError(f"cannot load {TOOL}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


class FakeStation:
    """Holds numbered frames and answers as the firmware's control.c does."""

    def __init__(self, tool: ModuleType, frames: dict[int, str], *, per_read: int = 2) -> None:
        self.tool = tool
        self.frames = dict(frames)
        self.first_unacked = min(frames, default=0)
        self.next_seq = max(frames, default=-1) + 1
        self.per_read = per_read
        self.outbox: list[bytes] = []
        self.lose_next_replies = 0
        self.damage_next_reply = False
        self.requests: list[str] = []
        self.update: bytearray | None = None
        self.update_size = 0
        self.update_sha256 = ""
        self.installed: bytes | None = None

    def write(self, data: bytes) -> None:
        parsed = self.tool.parse_line(data)
        assert parsed is not None, "the tool sent a line the station cannot read"
        request_id, text = parsed
        self.requests.append(text)
        replies = [self.tool.frame_line(request_id, reply) for reply in self.answer(text)]
        if self.lose_next_replies > 0:
            self.lose_next_replies -= 1
            return
        if self.damage_next_reply:
            self.damage_next_reply = False
            replies[-1] = replies[-1].replace(b"ok", b"oK")
        self.outbox.append(b"I (1234) radio: listening: lp1_monitor\n")  # log lines share the port
        self.outbox.extend(replies)

    def answer(self, text: str) -> list[str]:
        words = text.split()
        if text == "info":
            return [f"ok eui={EUI} fw=0.1.0-dev proto=1 build=receive_only pcb=1.0"]
        if text == "status":
            return [f"ok mode=lp1_monitor stored={len(self.frames)} first_unacked={self.first_unacked} next_seq={self.next_seq}"]
        if words[:2] == ["frames", "read"]:
            start = int(words[2])
            chosen = sorted(seq for seq in self.frames if seq >= start)[: self.per_read]
            lines = [f"frame {seq} {self.frames[seq]}" for seq in chosen]
            following = chosen[-1] + 1 if chosen else start
            more = int(any(seq >= following for seq in self.frames))
            return [*lines, f"ok count={len(chosen)} next={following} more={more}"]
        if words[:2] == ["frames", "ack"]:
            self.first_unacked = max(self.first_unacked, int(words[2]) + 1)
            if self.first_unacked >= self.next_seq:
                self.frames.clear()
            return [f"ok stored={len(self.frames)} first_unacked={self.first_unacked}"]
        if words[:2] == ["ota", "begin"]:
            self.update, self.update_size, self.update_sha256 = bytearray(), int(words[2]), words[3]
            return ["ok written=0 chunk=384"]
        if words[:2] == ["ota", "data"] and self.update is not None:
            offset, piece = int(words[2]), base64.b64decode(words[3])
            if offset + len(piece) == len(self.update):
                return [f"ok written={len(self.update)}"]  # sent again after a lost reply
            if offset != len(self.update):
                return ["err offset"]
            self.update.extend(piece)
            return [f"ok written={len(self.update)}"]
        if text == "ota end" and self.update is not None:
            if len(self.update) != self.update_size:
                return ["err incomplete"]
            if hashlib.sha256(self.update).hexdigest() != self.update_sha256:
                return ["err sha256"]
            self.installed = bytes(self.update)
            return ["ok restarting"]
        return ["err unknown_command"]

    def read_line(self, timeout: float) -> bytes | None:
        return self.outbox.pop(0) if self.outbox else None


class StationToolTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.tool = load_tool()
        cls.tool.REPLY_TIMEOUT_S = 0.01
        cls.parser = load_parser()
        cls.lines = FIXTURE.read_text(encoding="utf-8").splitlines()

    def station(self, count: int, **options: int) -> FakeStation:
        frames = {40 + i: self.lines[i % len(self.lines)] for i in range(count)}
        return FakeStation(self.tool, frames, **options)

    def test_lines_are_framed_as_the_firmware_frames_them(self) -> None:
        self.assertEqual(self.tool.crc16(b"123456789"), 0x29B1)
        line = self.tool.frame_line(7, "status")
        self.assertEqual(self.tool.parse_line(line), (7, "status"))
        self.assertIsNone(self.tool.parse_line(line.replace(b"status", b"statuS")))
        self.assertIsNone(self.tool.parse_line(b"I (12) main: a log line\n"))

    def test_pull_writes_a_file_protect_accepts_and_then_confirms(self) -> None:
        fake = self.station(5)
        client = self.tool.Station(fake.read_line, fake.write)
        with tempfile.TemporaryDirectory() as folder:
            path, count = client.pull(Path(folder), 1796208136)
            self.assertEqual(count, 5)
            self.assertEqual(path.name, f"{EUI}_1796208136.jsonl")
            log = self.parser.parse_station_jsonl(path.read_text(encoding="utf-8"))
        self.assertEqual((len(log.frames), log.errors), (5, []))
        # Three reads of two frames at most, then one confirmation of the last frame.
        self.assertEqual(fake.requests[-1], "frames ack 44")
        self.assertEqual(fake.frames, {})  # everything confirmed: the station erased its log

    def test_a_lost_or_damaged_reply_is_asked_again(self) -> None:
        fake = self.station(3)
        fake.lose_next_replies = 1
        client = self.tool.Station(fake.read_line, fake.write)
        self.assertEqual(client.ok("info")["eui"], EUI)
        fake.damage_next_reply = True
        self.assertEqual(client.ok("status")["stored"], "3")

    def test_nothing_is_confirmed_when_the_file_cannot_be_written(self) -> None:
        fake = self.station(3)
        client = self.tool.Station(fake.read_line, fake.write)
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / f"{EUI}_5.jsonl").write_text("already here", encoding="utf-8")
            with self.assertRaises(FileExistsError):
                client.pull(Path(folder), 5)
        self.assertEqual(len(fake.frames), 3)
        self.assertFalse(any(request.startswith("frames ack") for request in fake.requests))

    def test_an_interrupted_pull_loses_nothing(self) -> None:
        fake = self.station(4)
        client = self.tool.Station(fake.read_line, fake.write)
        fake.lose_next_replies = 99  # the cable is pulled
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(TimeoutError):
                client.pull(Path(folder), 6)
            fake.lose_next_replies = 0
            path, count = client.pull(Path(folder), 7)
            self.assertEqual(count, 4)
            self.assertEqual(len(list(Path(folder).iterdir())), 1)

    def test_update_sends_the_whole_image_and_survives_lost_replies(self) -> None:
        image = bytes(range(256)) * 5 + b"tail"  # not a multiple of the chunk size
        fake = self.station(0)
        client = self.tool.Station(fake.read_line, fake.write)
        original_write = fake.write
        sent = {"count": 0}

        def flaky_write(data: bytes) -> None:
            sent["count"] += 1
            if sent["count"] in (3, 4):
                fake.lose_next_replies = 1  # the chunk arrives, its reply does not
            original_write(data)

        client._write = flaky_write
        self.tool.update(client, image)
        self.assertEqual(fake.installed, image)

    def test_update_reports_a_refused_image(self) -> None:
        fake = self.station(0)
        client = self.tool.Station(fake.read_line, fake.write)
        original_answer = fake.answer
        fake.answer = lambda text: ["err image"] if text == "ota end" else original_answer(text)
        with self.assertRaises(RuntimeError):
            self.tool.update(client, b"not a firmware" * 40)
        self.assertIsNone(fake.installed)

    def test_no_new_frames(self) -> None:
        fake = self.station(0)
        client = self.tool.Station(fake.read_line, fake.write)
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(client.pull(Path(folder), 8), (None, 0))


if __name__ == "__main__":
    unittest.main()
