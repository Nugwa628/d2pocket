#!/usr/bin/env python3
"""Splits a recorded game connection into whole messages, by the tables in the game's own source."""

import pathlib
import re

SOURCE = pathlib.Path(__file__).resolve().parents[4]
MAX_MESSAGE = 0x204


class WireError(ValueError):
    """The stream can't be split to its last byte."""


def _table(path: str, name: str, count: int) -> tuple[int, ...]:
    text = (SOURCE / path).read_text(encoding="utf-8", errors="replace")
    m = re.search(rf"\b{name}\[{count}\]\s*=\s*\{{([^}}]*)\}}", text)
    if not m:
        raise WireError(f"{name}[{count}] not found in {path}")
    ours = re.sub(r"^#else.*?^#endif.*?$|^#.*?$|//.*?$", "", m[1], flags=re.M | re.S)  # of two entries the first is this build's
    values = tuple(int(x, 0) for x in ours.split(",") if x.strip())
    if len(values) != count:
        raise WireError(f"{name}: {len(values)} values, not {count}")
    return values


OUTGOING = _table("D2Net/Src/Server.cpp", "NET_D2GS_CLIENT_OUTGOING_SIZE", 113)
INCOMING = _table("D2Net/Src/Server.cpp", "NET_D2GS_CLIENT_INCOMING_SIZE", 181)
CODE_LENGTHS = _table("globals/Fog.cpp", "gabHuffmanCodeLengths", 256)


def _codes() -> list[int]:
    """CompressBuildHuffmanDecodeTable: longest codes first, counting up."""
    order = sorted(range(256), key=lambda s: -CODE_LENGTHS[s])
    codes = [0] * 256
    for prev, cur in zip(order, order[1:]):
        codes[cur] = codes[prev] + 1 >> CODE_LENGTHS[prev] - CODE_LENGTHS[cur]
    return codes


_CODES = _codes()
_LOOKUP = [0] * 0x10000
for _s in range(256):
    _first = _CODES[_s] << 16 - CODE_LENGTHS[_s]
    _LOOKUP[_first:_first + (1 << 16 - CODE_LENGTHS[_s])] = [_s] * (1 << 16 - CODE_LENGTHS[_s])


def pack(data: bytes) -> bytes:
    acc = bits = 0
    for b in data:
        acc = acc << CODE_LENGTHS[b] | _CODES[b]
        bits += CODE_LENGTHS[b]
    pad = -bits % 8
    return (acc << pad).to_bytes((bits + pad) // 8, "big")


def unpack(data: bytes) -> bytes:
    out = bytearray()
    acc = bits = pos = 0
    while True:
        while bits < 16 and pos < len(data):
            acc = acc << 8 | data[pos]
            pos += 1
            bits += 8
        sym = _LOOKUP[(acc << 16 - bits if bits < 16 else acc >> bits - 16) & 0xFFFF]
        if CODE_LENGTHS[sym] > bits:
            break
        out.append(sym)
        bits -= CODE_LENGTHS[sym]
        acc &= (1 << bits) - 1
    if bits > 7 or acc:
        raise WireError(f"packed frame ends in {bits} bits that are no padding")
    return bytes(out)


def _u16(b, at: int) -> int:
    return b[at] | b[at + 1] << 8


def outgoing_size(b) -> int | None:
    """Size of the message at the start of b, None while more bytes are needed."""
    op = b[0]
    if op == 0xFF:
        return 16
    size = OUTGOING[op] if op < len(OUTGOING) else 0
    if size == 0:
        raise WireError(f"client message 0x{op:02x} has no size")
    if size > 0:
        return size
    if op in (0x14, 0x15):
        end = 3
        for _ in range(3):
            end = b.find(0, end) + 1
            if end == 0:
                if len(b) > MAX_MESSAGE:
                    raise WireError(f"client message 0x{op:02x} without its three string ends")
                return None
        return end
    if op == 0x66:
        return None if len(b) < 3 else _u16(b, 1) + 3
    if op == 0x6C:
        return None if len(b) < 6 else b[1] + 7
    raise WireError(f"client message 0x{op:02x}: size rule unknown")


# Number: (bytes needed to know the size, size), as GetIncomingPacketSizeFromTableAndVariableSize has them.
_INCOMING_RULES = {
    0x16: (13, lambda b: _u16(b, 1)),
    0x3E: (2, lambda b: b[1]),
    0x5B: (34, lambda b: _u16(b, 1)),
    0x94: (9, lambda b: 3 * (b[1] + 2)),
    0x9C: (3, lambda b: b[2]),
    0x9D: (3, lambda b: b[2]),
    0xA6: (4, lambda b: _u16(b, 2)),
    0xA8: (7, lambda b: b[6]),
    0xAA: (7, lambda b: b[6]),
    0xAC: (13, lambda b: b[12]),
    0xAE: (3, lambda b: _u16(b, 1) + 3),
    0xAF: (2, lambda b: b[1] + 1 if b[1] else 2),
    0xB3: (8, lambda b: b[1] + 7),
}


def incoming_size(b) -> int | None:
    op = b[0]
    size = INCOMING[op] if op < len(INCOMING) else 0
    if size == 0:
        raise WireError(f"server message 0x{op:02x} has no size")
    if size > 0:
        return size
    if op == 0x26:
        end = 10
        for _ in range(2):
            end = b.find(0, end) + 1 if len(b) > end else 0
            if end == 0:
                return None
        return end
    if op not in _INCOMING_RULES:
        raise WireError(f"server message 0x{op:02x}: size rule unknown")
    need, rule = _INCOMING_RULES[op]
    return None if len(b) < need else rule(b)


def _take(buf: bytearray, size_of) -> bytes | None:
    size = size_of(buf) if buf else None
    if size is None:
        return None
    if not 0 < size <= MAX_MESSAGE:
        raise WireError(f"message 0x{buf[0]:02x} gives its size as {size}")
    if len(buf) < size:
        return None
    msg = bytes(buf[:size])
    del buf[:size]
    return msg


class Outgoing:
    """Client to server: plain messages one after the other."""

    def __init__(self):
        self._buf = bytearray()

    def feed(self, data: bytes) -> list[bytes]:
        self._buf += data
        return list(iter(lambda: _take(self._buf, outgoing_size), None))

    def finish(self) -> list[bytes]:
        if self._buf:
            raise WireError(f"{len(self._buf)} bytes left at the end, starting with 0x{self._buf[0]:02x}")
        return []


class Incoming:
    """Server to client: one plain greeting, then packed frames that each hold whole messages.

    A host that ends sends a last plain 0xB0 (QServerFreeAndSend0xB0ToEveryone); only the end of the stream tells it from a frame of 176 bytes.
    """

    def __init__(self):
        self._buf = bytearray()
        self._packed = False
        self.frames = 0

    def feed(self, data: bytes) -> list[bytes]:
        self._buf += data
        out: list[bytes] = []
        while self._buf:
            if not self._packed:
                msg = _take(self._buf, incoming_size)
                if msg is None:
                    break
                if msg[0] != 0xAF or msg[1] != 1:
                    raise WireError(f"stream starts with {msg[:2].hex()}, not with the greeting af01")
                self._packed = True
                out.append(msg)
                continue
            head = 1 if self._buf[0] < 0xF0 else 2
            if len(self._buf) < head:
                break
            size = self._buf[0] if head == 1 else (self._buf[0] & 0xF) << 8 | self._buf[1]
            if size <= head or head == 2 and size < 0xF0:
                raise WireError(f"frame of size {size} with a header of {head}")
            if len(self._buf) < size:
                break
            inner = bytearray(unpack(bytes(self._buf[head:size])))
            del self._buf[:size]
            self.frames += 1
            out += iter(lambda: _take(inner, incoming_size), None)
            if inner:
                raise WireError(f"frame ends inside message 0x{inner[0]:02x}, {len(inner)} bytes over")
        return out

    def finish(self) -> list[bytes]:
        if self._packed and self._buf == b"\xb0":
            return [b"\xb0"]
        if self._buf:
            raise WireError(f"{len(self._buf)} bytes left at the end")
        return []
