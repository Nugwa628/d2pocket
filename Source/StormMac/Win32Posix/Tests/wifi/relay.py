#!/usr/bin/env python3
"""Relay between the game's client and server on loopback: records both ways, with a place for a filter."""

import argparse
import contextlib
from dataclasses import dataclass, field
import hashlib
import importlib
import json
import pathlib
import signal
import socket
import struct
import subprocess
import sys
import threading
import time

import wire

# When run as __main__, register as "relay" so external filters importing relay share the same Refused class.
if __name__ == "__main__":
    sys.modules.setdefault("relay", sys.modules[__name__])

GAME_PORT = 4000
RELAY_PORT = 4001
_MARK = 0x50
_SO_MARK = 36
_TCPI_BYTES_RECEIVED = 128
STATES = ("admitted", "joining", "playing", "leaving")


class RecordingError(RuntimeError):
    """The recording doesn't account for every byte."""


class Refused(Exception):
    """Raised by a filter: the relay closes this connection."""


class PassAll:
    """The place for a filter: one object per connection, asked for every piece before it goes on.

    feed gives back the bytes to pass on (b"" to hold them), or raises Refused.
    """

    def feed(self, way: str, data: bytes) -> bytes:
        return data


class UploadSwitch(PassAll):
    """Passes whole client messages; the old character upload 0x6C only when it is allowed."""

    def __init__(self, allow_upload: bool):
        self._allow = allow_upload
        self._split = wire.Outgoing()

    def feed(self, way: str, data: bytes) -> bytes:
        if way != "C":
            return data
        try:
            whole = self._split.feed(data)
        except wire.WireError as exc:
            raise Refused(str(exc)) from exc
        if not self._allow and any(m[0] == 0x6C for m in whole):
            raise Refused("client message 0x6c: the upload is switched off")
        return b"".join(whole)


class SlowServer(PassAll):
    """What the server says to a guest arrives late, piece by piece, so that joining takes seconds."""

    def __init__(self):
        self._guest = False

    def feed(self, way: str, data: bytes) -> bytes:
        self._guest |= way == "C" and data[0] == 0x68
        if way == "S" and self._guest:
            time.sleep(0.2)
        return data


def _kernel_received(sock: socket.socket) -> int:
    info = sock.getsockopt(socket.IPPROTO_TCP, socket.TCP_INFO, 256)
    return struct.unpack_from("<Q", info, _TCPI_BYTES_RECEIVED)[0]


class Relay:
    """Accepts on listen, connects each client on to target and writes one JSON line per piece."""

    def __init__(self, listen: tuple[str, int], target: tuple[str, int], out: pathlib.Path, filter_factory=PassAll):
        for host, _ in (listen, target):
            if not host.startswith("127."):
                raise ValueError(f"{host} is not a loopback address")
        self._target = target
        self._filter_factory = filter_factory
        self._out = open(out, "w", encoding="ascii", buffering=1)
        self._lock = threading.Lock()
        self._changed = threading.Condition(self._lock)
        self._t0 = time.monotonic()
        self._opened = self._ended = 0
        self.failed = False
        self._pumps: list[threading.Thread] = []
        self._live: set[socket.socket] = set()
        self._srv = socket.create_server(listen)
        self.address = self._srv.getsockname()
        self._write({"unix": time.time()})
        self._acceptor = threading.Thread(target=self._accept, daemon=True)
        self._acceptor.start()

    def __enter__(self) -> "Relay":
        return self

    def __exit__(self, *exc) -> None:
        self.close()

    def _write(self, rec: dict) -> None:
        with self._lock:
            self._out.write(json.dumps({"t": round(time.monotonic() - self._t0, 6), **rec}) + "\n")

    def _accept(self) -> None:
        while True:
            try:
                client, peer = self._srv.accept()
            except OSError:
                return
            up = socket.socket()
            with contextlib.suppress(PermissionError):
                up.setsockopt(socket.SOL_SOCKET, _SO_MARK, _MARK)
            try:
                up.connect(self._target)
            except OSError as exc:
                self._write({"error": f"no server: {exc}"})
                client.close()
                continue
            for s in (client, up):
                s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            with self._lock:
                self._opened += 1
                conn = self._opened
                self._live |= {client, up}
            self._write({"conn": conn, "open": f"{peer[0]}:{peer[1]}"})
            guard, pair = self._filter_factory(), threading.Barrier(2, action=lambda c=client, u=up: self._closed(c, u))
            flock = threading.Lock()
            for way, src, dst in (("C", client, up), ("S", up, client)):
                th = threading.Thread(target=self._pump, args=(conn, way, src, dst, guard, flock, pair), daemon=True)
                self._pumps.append(th)
                th.start()

    def _closed(self, client: socket.socket, up: socket.socket) -> None:
        for s in (client, up):
            s.close()
        with self._changed:
            self._live -= {client, up}
            self._ended += 1
            self._changed.notify_all()

    def _why(self, exc: Exception) -> str:
        """A filter that breaks closes the connection like one that refuses, and the relay ends with an error."""
        if isinstance(exc, Refused):
            return str(exc) or "refused"
        self.failed = True
        return f"filter failed: {type(exc).__name__}: {exc}"

    def _recv(self, sock: socket.socket) -> bytes:
        return sock.recv(65536)

    def _pump(self, conn, way, src, dst, guard, flock, pair) -> None:
        count, digest, how, refused, dst_open = 0, hashlib.sha256(), "eof", None, True
        while True:
            try:
                data = self._recv(src)
            except OSError as exc:
                how = type(exc).__name__
                break
            if not data:
                break
            count += len(data)
            digest.update(data)
            try:
                with flock:
                    passed = guard.feed(way, data)
                    rec = {"conn": conn, "way": way, "hex": data.hex()}
                    if passed != data:
                        rec["passed"] = passed.hex()
                    self._write(rec)
            except Exception as exc:
                refused = self._why(exc)
                self._write({"conn": conn, "way": way, "hex": data.hex(), "passed": ""})
                break
            if passed and dst_open:
                try:
                    dst.sendall(passed)
                except OSError:
                    dst_open = False
        if refused is None and hasattr(guard, "end"):
            try:
                with flock:
                    tail = guard.end(way)
                    if tail:
                        self._write({"conn": conn, "way": way, "hex": "", "passed": tail.hex()})
                if tail and dst_open:
                    with contextlib.suppress(OSError):
                        dst.sendall(tail)
            except Exception as exc:
                refused = self._why(exc)
        end = {"conn": conn, "way": way, "end": how, "bytes": count, "sha256": digest.hexdigest()}
        # The end mark of the other side counts as one byte in the kernel.
        end["kernel"] = _kernel_received(src) - (how == "eof" and refused is None)
        if refused:
            end["refused"] = refused
        self._write(end)
        for s in (src, dst) if refused or how != "eof" else (dst,):
            with contextlib.suppress(OSError):
                s.shutdown(socket.SHUT_RDWR if refused or how != "eof" else socket.SHUT_WR)
        pair.wait()

    def wait_closed(self, count: int, timeout: float) -> None:
        with self._changed:
            if not self._changed.wait_for(lambda: self._ended >= count, timeout):
                raise TimeoutError(f"{self._ended} of {count} connections ended")

    def close(self) -> None:
        with contextlib.suppress(OSError):
            self._srv.shutdown(socket.SHUT_RDWR)
        self._srv.close()
        self._acceptor.join(5)
        with self._lock:
            live = list(self._live)
        for s in live:
            with contextlib.suppress(OSError):
                s.shutdown(socket.SHUT_RDWR)
        for th in self._pumps:
            th.join(5)
        self._write({"closed": self._opened})
        self._out.close()


@dataclass
class Message:
    t: float
    way: str
    data: bytes
    state: str


@dataclass
class Connection:
    number: int
    peer: str
    opened: float
    messages: list[Message] = field(default_factory=list)
    bytes: dict[str, int] = field(default_factory=dict)
    ends: dict[str, str] = field(default_factory=dict)
    end_times: dict[str, float] = field(default_factory=dict)
    refused: str = ""

    @property
    def role(self) -> str:
        first = next((m.data[0] for m in self.messages if m.way == "C"), None)
        return {0x67: "host", 0x68: "guest"}.get(first, "nobody")


def read_recording(path, allow_cut: bool = False) -> list[Connection]:
    """Every connection split into messages; raises unless each byte belongs to one.

    allow_cut: a process was killed on purpose, so a stream that ended in a reset may stop inside a message.
    """
    conns: dict[int, Connection] = {}
    split: dict[tuple[int, str], object] = {}
    seen: dict[tuple[int, str], list] = {}
    state: dict[int, str] = {}
    closed = None
    for no, line in enumerate(pathlib.Path(path).read_text(encoding="ascii").splitlines(), 1):
        try:
            rec = json.loads(line)
        except ValueError as exc:
            raise RecordingError(f"{path}:{no}: {exc}") from exc
        if closed is not None:
            raise RecordingError(f"{path}:{no}: a line after the end")
        if "closed" in rec:
            closed = rec["closed"]
            continue
        n = rec.get("conn")
        if n is None:
            continue
        if "open" in rec:
            conns[n] = Connection(n, rec["open"], rec["t"])
            state[n] = "admitted"
            for way, cls in (("C", wire.Outgoing), ("S", wire.Incoming)):
                split[n, way], seen[n, way] = cls(), [0, hashlib.sha256()]
            continue
        conn, way = conns[n], rec["way"]
        where = f"{path}:{no}: connection {n} {way}"
        if "hex" in rec:
            if way in conn.ends:
                raise RecordingError(f"{where}: bytes after the end")
            data = bytes.fromhex(rec["hex"])
            seen[n, way][0] += len(data)
            seen[n, way][1].update(data)
            try:
                whole = split[n, way].feed(data)
            except wire.WireError as exc:
                raise RecordingError(f"{where}: {exc}") from exc
            for m in whole:
                conn.messages.append(Message(rec["t"], way, m, state[n]))
                if way == "C":
                    state[n] = {0x67: "joining", 0x68: "joining", 0x6B: "playing", 0x69: "leaving"}.get(m[0], state[n])
            continue
        count, digest = seen[n, way]
        if (rec["bytes"], rec["sha256"]) != (count, digest.hexdigest()):
            raise RecordingError(f"{where}: {count} bytes on file, {rec['bytes']} were recorded, or others")
        if rec["kernel"] != count and not rec.get("refused"):
            raise RecordingError(f"{where}: {count} bytes on file, the kernel received {rec['kernel']}")
        conn.refused = conn.refused or rec.get("refused", "")
        if not conn.refused and not (allow_cut and rec["end"] != "eof"):
            try:
                conn.messages += [Message(rec["t"], way, m, state[n]) for m in split[n, way].finish()]
            except wire.WireError as exc:
                raise RecordingError(f"{where}: {exc}") from exc
        conn.bytes[way], conn.ends[way], conn.end_times[way] = count, rec["end"], rec["t"]
    if closed is None or closed != len(conns) or any(len(c.ends) != 2 for c in conns.values()):
        raise RecordingError(f"{path}: the recording has no proper end")
    return list(conns.values())


def redirect_game_port() -> None:
    """Sends every connection to the game's port to the relay instead, except the relay's own."""
    subprocess.run(
        ["nft", "-f", "-"],
        input="table ip wifi_relay {\nchain out {\ntype nat hook output priority -100;\n"
        f"meta mark {_MARK} return\ntcp dport {GAME_PORT} redirect to :{RELAY_PORT}\n}}\n}}\n",
        text=True,
        check=True,
    )


def load_filter(name: str):
    module, _, cls = name.partition(":")
    return getattr(importlib.import_module(module), cls)


def _main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description="Record the game's port 4000 in this loopback-only namespace.")
    ap.add_argument("out", type=pathlib.Path)
    ap.add_argument("--filter", help="module:Class, one object per connection, with feed(way, bytes) -> bytes")
    ap.add_argument("--upload", choices=("pass", "refuse"), default="pass", help="the old character upload, 0x6C")
    ap.add_argument("--check", action="store_true", help="only read OUT and say whether it accounts for every byte")
    args = ap.parse_args(argv)
    if args.check:
        for c in read_recording(args.out):
            print(f"{c.number} {c.role}: {len(c.messages)} messages, {c.bytes['C']} bytes up, {c.bytes['S']} down, ends {c.ends}")
        return 0
    factory = load_filter(args.filter) if args.filter else PassAll if args.upload == "pass" else lambda: UploadSwitch(False)
    stop = {signal.SIGTERM, signal.SIGINT}
    signal.pthread_sigmask(signal.SIG_BLOCK, stop)
    with Relay(("127.0.0.1", RELAY_PORT), ("127.0.0.1", GAME_PORT), args.out, factory) as r:
        redirect_game_port()
        print("ready", flush=True)
        signal.sigwait(stop)
    return 1 if r.failed else 0


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
