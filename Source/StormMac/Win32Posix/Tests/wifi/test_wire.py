#!/usr/bin/env python3
"""Unit tests for wire.py and relay.py: made-up streams only, no game files."""

import json
import pathlib
import socket
import tempfile
import threading
import unittest

import relay
import wire


def _frame(raw: bytes) -> bytes:
    packed = wire.pack(raw)
    n = len(packed) + 1
    if n < 0xF0:
        return bytes([n]) + packed
    n += 1
    return bytes([n >> 8 | 0xF0, n & 0xFF]) + packed


WALK = bytes([0x01, 1, 0, 2, 0])
PING = bytes([0x6D]) + bytes(12)
CHAT = bytes([0x15, 1, 0]) + b"hello\0\0\0"
UPLOAD = bytes([0x6C, 3]) + (3).to_bytes(4, "little") + b"abc\0"
LOGON = bytes([0x68]) + bytes(0x24)
GREETING = b"\xaf\x01"


class TestTables(unittest.TestCase):
    def test_sizes_come_from_the_game_source(self):
        self.assertEqual((len(wire.OUTGOING), len(wire.INCOMING), len(wire.CODE_LENGTHS)), (113, 181, 256))
        self.assertEqual((wire.OUTGOING[0x01], wire.OUTGOING[0x6D], wire.OUTGOING[0x68]), (5, 13, 0x25))
        self.assertEqual((wire.INCOMING[0x8F], wire.INCOMING[0xAE], wire.INCOMING[0xB4]), (0x21, -1, 5))

    def test_code_is_complete_and_prefix_free(self):
        self.assertEqual(sum(2 ** -n for n in wire.CODE_LENGTHS), 1)
        for sym in range(256):
            self.assertEqual(wire.unpack(wire.pack(bytes([sym]) * 3)), bytes([sym]) * 3)


class TestOutgoing(unittest.TestCase):
    def test_every_cut_gives_the_same_messages(self):
        stream = LOGON + UPLOAD + WALK + CHAT + PING + b"\x69"
        want = [LOGON, UPLOAD, WALK, CHAT, PING, b"\x69"]
        for cut in range(len(stream) + 1):
            s = wire.Outgoing()
            self.assertEqual(s.feed(stream[:cut]) + s.feed(stream[cut:]), want)
            s.finish()
        s = wire.Outgoing()
        self.assertEqual([m for b in stream for m in s.feed(bytes([b]))], want)

    def test_refuses_what_has_no_size(self):
        for bad in (b"\x00", b"\x2b", b"\x71", b"\xfe", b"\x66\xff\xff" + bytes(3), CHAT[:3] + b"x" * 0x204):
            with self.assertRaises(wire.WireError):
                wire.Outgoing().feed(bad)

    def test_rest_at_the_end_is_an_error(self):
        s = wire.Outgoing()
        s.feed(WALK + PING[:-1])
        with self.assertRaisesRegex(wire.WireError, "12 bytes"):
            s.finish()


class TestIncoming(unittest.TestCase):
    def test_frames_of_both_header_sizes_at_every_cut(self):
        small, big = b"\x8f" + bytes(32), b"\xae" + (500).to_bytes(2, "little") + bytes(range(1, 251)) * 2
        self.assertGreater(len(_frame(big)), 0xF0)
        stream = GREETING + _frame(small) + _frame(big) + _frame(b"\x02\x02")
        want = [GREETING, small, big, b"\x02", b"\x02"]
        for cut in range(len(stream) + 1):
            s = wire.Incoming()
            self.assertEqual(s.feed(stream[:cut]) + s.feed(stream[cut:]), want)
            s.finish()

    def test_the_hosts_last_byte_is_not_packed(self):
        for rest, good in ((b"\xb0", True), (b"\xb0\x01", False), (b"\xb1", False), (_frame(b"\x02")[:1], False)):
            s = wire.Incoming()
            self.assertEqual(s.feed(GREETING + _frame(b"\x02") + rest), [GREETING, b"\x02"])
            if good:
                self.assertEqual(s.finish(), [b"\xb0"])
            else:
                self.assertRaises(wire.WireError, s.finish)

    def test_bad_frames(self):
        bad = {
            "size 0": b"\x00",
            "only a header": b"\x01",
            "long header, only itself": b"\xf0\x02",
            "long header for a short frame": b"\xf0\x05" + bytes(3),
            "other compression table": None,
            "no size in the table": _frame(b"\x17"),
            "message cut by its frame": _frame(b"\x8f" + bytes(5)),
        }
        for what, data in bad.items():
            with self.subTest(what), self.assertRaises(wire.WireError):
                wire.Incoming().feed(b"\xaf\x81" + bytes(128) if data is None else GREETING + data)

    def test_left_over_bits_must_be_padding(self):
        def packed_with(padding):
            return next(p for a in range(256) for b in range(256) if -(wire.CODE_LENGTHS[a] + wire.CODE_LENGTHS[b]) % 8 == padding for p in [wire.pack(bytes([a, b]))])

        full, two_free = packed_with(0), bytearray(packed_with(2))
        two_free[-1] |= 1
        for bad in (full + b"\0", bytes(two_free)):
            with self.assertRaises(wire.WireError):
                wire.unpack(bad)


class TestRecording(unittest.TestCase):
    def _record(self, tmp, filter_factory=relay.PassAll, up=LOGON + WALK * 3 + CHAT + b"\x69", down=GREETING + _frame(b"\x02") * 4):
        """Sends a small session through a real relay on loopback; what each end got, and the recording."""
        path = pathlib.Path(tmp) / "wire.jsonl"
        srv = socket.create_server(("127.0.0.1", 0))
        got = {}

        def serve():
            c, _ = srv.accept()
            with c:
                c.sendall(down)
                c.shutdown(socket.SHUT_WR)
                got["server"] = b"".join(iter(lambda: c.recv(4096), b""))

        th = threading.Thread(target=serve)
        th.start()
        with relay.Relay(("127.0.0.1", 0), srv.getsockname(), path, filter_factory) as r:
            with socket.create_connection(r.address) as c:
                for b in up:
                    c.sendall(bytes([b]))
                c.shutdown(socket.SHUT_WR)
                try:
                    got["client"] = b"".join(iter(lambda: c.recv(4096), b""))
                except ConnectionResetError:
                    got["client"] = None
            r.wait_closed(1, 5)
        th.join(5)
        srv.close()
        return got, path

    def test_both_ways_unchanged_and_whole(self):
        up, down = LOGON + WALK * 3 + CHAT + b"\x69", GREETING + _frame(b"\x02") * 4
        with tempfile.TemporaryDirectory() as tmp:
            got, path = self._record(tmp)
            self.assertEqual((got["server"], got["client"]), (up, down))
            conn, = relay.read_recording(path)
            self.assertEqual([m.data for m in conn.messages if m.way == "C"], [LOGON, WALK, WALK, WALK, CHAT, b"\x69"])
            self.assertEqual([m.data for m in conn.messages if m.way == "S"], [GREETING] + [b"\x02"] * 4)
            self.assertEqual([m.state for m in conn.messages if m.way == "C"], ["admitted"] + ["joining"] * 5)
            times = [m.t for m in conn.messages]
            self.assertEqual(times, sorted(times))

    def test_notices_a_lost_an_added_and_a_changed_byte(self):
        with tempfile.TemporaryDirectory() as tmp:
            _, path = self._record(tmp)
            lines = path.read_text().splitlines()
            for way in "CS":
                at = [i for i, x in enumerate(lines) if json.loads(x).get("way") == way and "hex" in json.loads(x)]
                for i in (at[0], at[len(at) // 2], at[-1]):
                    for what, change in {
                        "lost": lambda h: h[2:],
                        "added": lambda h: h + "00",
                        "changed": lambda h: f"{int(h[:2], 16) ^ 1:02x}" + h[2:],
                    }.items():
                        rec = json.loads(lines[i])
                        rec["hex"] = change(rec["hex"])
                        path.write_text("\n".join(lines[:i] + [json.dumps(rec)] + lines[i + 1:]) + "\n")
                        with self.subTest(way=way, line=i, what=what), self.assertRaises(relay.RecordingError):
                            relay.read_recording(path)

    def test_byte_lost_before_recording_shows_in_the_kernel_count(self):
        real = relay.Relay._recv

        def lossy(self, sock):
            data = real(self, sock)
            return data[:-1] if len(data) > 1 else data

        with tempfile.TemporaryDirectory() as tmp:
            relay.Relay._recv = lossy
            try:
                _, path = self._record(tmp)
            finally:
                relay.Relay._recv = real
            with self.assertRaisesRegex(relay.RecordingError, "kernel"):
                relay.read_recording(path)

    def test_recording_without_its_end_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            _, path = self._record(tmp)
            path.write_text("".join(x + "\n" for x in path.read_text().splitlines()[:-1]))
            with self.assertRaises(relay.RecordingError):
                relay.read_recording(path)

    def test_upload_switch(self):
        up = LOGON + UPLOAD + b"\x6b"
        with tempfile.TemporaryDirectory() as tmp:
            got, _ = self._record(tmp, lambda: relay.UploadSwitch(True), up=up)
            self.assertEqual(got["server"], up)
            got, path = self._record(tmp, lambda: relay.UploadSwitch(False), up=up)
            self.assertIn(got["server"], (b"", LOGON))
            conn, = relay.read_recording(path)
            self.assertIn("0x6c", conn.refused)


if __name__ == "__main__":
    unittest.main()
