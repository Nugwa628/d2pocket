#!/usr/bin/env python3
"""Headless multiplayer test bench for Diablo II / Median XL in a loopback-only netns."""

import argparse
import atexit
from dataclasses import dataclass, field
import json
import os
import pathlib
import re
import shutil
import signal
import struct
import subprocess
import sys
import time

from PIL import Image

import items
import net

MAX_CLIENTS = 10
MIN_MEM_GIB = 12
SKIP_EXIT_CODE = 77
DEFAULT_PORT = 4000
ESC_SAVE_EXIT_XY = (400, 260)


class BenchError(RuntimeError):
    """Raised on bench operational failures."""


class BenchSkipped(Exception):
    """Raised when required external inputs (binary/data/saves/out) are absent."""

    def __init__(self, missing: list[str]):
        self.missing = missing
        super().__init__("skipped: missing " + ", ".join(missing))


class InsufficientMemoryError(BenchError):
    """Raised when available system memory is below MIN_MEM_GIB."""


def available_memory_bytes() -> int:
    with open("/proc/meminfo", "r", encoding="ascii") as fp:
        for line in fp:
            if line.startswith("MemAvailable:"):
                return int(line.split()[1]) * 1024
    raise BenchError("Could not read MemAvailable from /proc/meminfo")


def check_memory(min_gib: int = MIN_MEM_GIB) -> float:
    avail_gib = available_memory_bytes() / (1024 ** 3)
    if avail_gib < min_gib:
        raise InsufficientMemoryError(f"Refusing to start: {avail_gib:.1f} GiB available (< {min_gib} GiB required)")
    return avail_gib


def is_loopback_only_netns() -> bool:
    proc = subprocess.run(["ip", "-o", "link", "show"], capture_output=True, text=True)
    if proc.returncode != 0:
        return False
    lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip()]
    if len(lines) != 1:
        return False
    m = re.match(r"^\d+:\s+([^:]+):\s+<([^>]+)>", lines[0])
    return bool(m and m.group(1) == "lo" and "UP" in m.group(2).split(","))


def ensure_loopback_netns(argv: list[str] | None = None) -> None:
    """Re-executes the current Python process inside `unshare -rn` with only `lo` up."""
    if is_loopback_only_netns():
        return
    if os.environ.get("_D2BENCH_NETNS") == "1":
        raise BenchError("unshare -rn did not give a loopback-only network namespace")
    cmd_argv = sys.argv if argv is None else argv
    env = dict(os.environ)
    env["_D2BENCH_NETNS"] = "1"
    os.execvpe(
        "unshare",
        ["unshare", "-rn", "/bin/sh", "-c", 'ip link set lo up && exec "$@"', "_", sys.executable, *cmd_argv],
        env,
    )


def rename_save_bytes(raw: bytes, new_name: str) -> bytes:
    """Returns a copy of a .d2s byte buffer renamed to new_name with updated checksum."""
    enc = new_name.encode("ascii")
    if not (2 <= len(enc) <= 15):
        raise ValueError(f"Character name must be 2..15 ASCII chars, got {new_name!r}")
    buf = bytearray(raw)
    buf[20:36] = enc.ljust(16, b"\0")
    buf[12:16] = bytes(4)
    struct.pack_into("<I", buf, 12, items.calc_checksum(bytes(buf)))
    return bytes(buf)


def find_default_save(saves_dir: pathlib.Path, game: str) -> pathlib.Path:
    """The first character in the game's own folder below saves_dir: d2 or median."""
    cands = sorted((saves_dir / game).glob("*.d2s"))
    if not cands:
        raise BenchError(f"No .d2s files found in {saves_dir / game}")
    return cands[0]


@dataclass
class BenchConfig:
    binary: pathlib.Path
    data_d2: pathlib.Path | None
    data_median: pathlib.Path | None
    saves_dir: pathlib.Path
    out_dir: pathlib.Path
    record: bool = False
    relay_args: tuple[str, ...] = ()

    def data_dir_for(self, game: str) -> pathlib.Path:
        if game == "d2":
            if self.data_d2 is None:
                raise BenchSkipped(["D2BENCH_DATA_D2 (--data-d2)"])
            return self.data_d2
        if game == "median":
            if self.data_median is None:
                raise BenchSkipped(["D2BENCH_DATA_MEDIAN (--data-median)"])
            return self.data_median
        raise ValueError(f"Unknown game {game!r}; expected 'd2' or 'median'")

    @classmethod
    def from_args(cls, ns: argparse.Namespace, need_games: tuple[str, ...] = ("d2",)) -> "BenchConfig":
        def pick(attr: str, env_key: str) -> pathlib.Path | None:
            val = getattr(ns, attr, None) or os.environ.get(env_key)
            return pathlib.Path(val).resolve() if val else None

        binary = pick("binary", "D2BENCH_BIN")
        data_d2 = pick("data_d2", "D2BENCH_DATA_D2")
        data_median = pick("data_median", "D2BENCH_DATA_MEDIAN")
        saves_dir = pick("saves", "D2BENCH_SAVES")
        out_dir = pick("out", "D2BENCH_OUT")

        missing: list[str] = []
        if not binary or not binary.is_file():
            missing.append("D2BENCH_BIN (--bin)")
        if "d2" in need_games and (not data_d2 or not data_d2.is_dir()):
            missing.append("D2BENCH_DATA_D2 (--data-d2)")
        if "median" in need_games and (not data_median or not data_median.is_dir()):
            missing.append("D2BENCH_DATA_MEDIAN (--data-median)")
        if not saves_dir or not saves_dir.is_dir():
            missing.append("D2BENCH_SAVES (--saves)")
        if not out_dir:
            missing.append("D2BENCH_OUT (--out)")
        if missing:
            raise BenchSkipped(missing)
        assert binary is not None and saves_dir is not None and out_dir is not None
        return cls(binary=binary, data_d2=data_d2, data_median=data_median, saves_dir=saves_dir, out_dir=out_dir)


def add_common_args(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--bin", dest="binary", help="Path to headless Linux diablo2 binary (or D2BENCH_BIN)")
    parser.add_argument("--data-d2", dest="data_d2", help="Diablo II MPQ directory (or D2BENCH_DATA_D2)")
    parser.add_argument("--data-median", dest="data_median", help="Median XL 2012 MPQ directory (or D2BENCH_DATA_MEDIAN)")
    parser.add_argument("--saves", dest="saves", help="Read-only saves directory (or D2BENCH_SAVES)")
    parser.add_argument("--out", dest="out", help="Output directory for run files (or D2BENCH_OUT)")


def _image_signature(path: pathlib.Path) -> bytes:
    with Image.open(path) as im:
        return im.convert("RGB").resize((64, 48)).tobytes()


def image_diff_ratio(path_a: pathlib.Path, path_b: pathlib.Path) -> float:
    a = _image_signature(path_a)
    b = _image_signature(path_b)
    diff = sum(1 for x, y in zip(a, b) if abs(x - y) > 12)
    return diff / len(a)


def is_ingame_image(path: pathlib.Path) -> bool:
    """Detects the in-game HUD by checking the red life orb and blue mana orb."""
    with Image.open(path) as im:
        rgb = im.convert("RGB")
        w, h = rgb.size
        if w < 640 or h < 480:
            return False
        lx, ly = int(w * 68 / 800), int(h * 530 / 600)
        mx, my = int(w * 732 / 800), int(h * 530 / 600)
        lr, lg, lb = rgb.getpixel((lx, ly))
        mr, mg, mb = rgb.getpixel((mx, my))
        # Life orb is strongly red; mana orb is strongly blue; loading/menu screens are dark or gray there.
        life_ok = lr >= 55 and lr > lb + 30
        mana_ok = mb >= 55 and mb > mr + 30
        return life_ok and mana_ok


def is_esc_menu_image(path: pathlib.Path) -> bool:
    """Detects the open Esc menu by the gold letters of its lowest line, where the game itself has next to none."""
    with Image.open(path) as im:
        rgb = im.convert("RGB")
        w, h = rgb.size
        line = rgb.crop((w * 200 // 800, h * 285 // 600, w * 600 // 800, h * 335 // 600))
        px = line.tobytes()
        gold = sum(1 for r, g, b in zip(px[0::3], px[1::3], px[2::3]) if r > 110 and g > 85 and r > b + 30)
        return gold / (line.width * line.height) > 0.025


def tcp_state(port: int = DEFAULT_PORT) -> dict:
    """Queries live TCP listener and established connections on port via `ss`."""
    listen_proc = subprocess.run(["ss", "-tlpnH", f"sport = :{port}"], capture_output=True, text=True)
    estab_proc = subprocess.run(["ss", "-tipnH", f"sport = :{port}"], capture_output=True, text=True)
    client_proc = subprocess.run(["ss", "-tipnH", f"dport = :{port}"], capture_output=True, text=True)

    listening = bool(listen_proc.stdout.strip())
    estab_peers: list[str] = []
    for line in estab_proc.stdout.splitlines():
        if line.startswith("ESTAB"):
            parts = line.split()
            if len(parts) >= 5:
                estab_peers.append(parts[4])

    client_pids: dict[int, list[tuple[str, str]]] = {}
    for line in client_proc.stdout.splitlines():
        if not line.startswith("ESTAB"):
            continue
        parts = line.split()
        local_ep = parts[3] if len(parts) >= 5 else ""
        peer_ep = parts[4] if len(parts) >= 5 else ""
        for pm in re.finditer(r"pid=(\d+)", line):
            pid = int(pm.group(1))
            client_pids.setdefault(pid, []).append((local_ep, peer_ep))

    return {"listening": listening, "estab_count": len(estab_peers), "estab_peers": estab_peers, "client_pids": client_pids}


@dataclass
class Client:
    name: str
    role: str
    game: str
    addr: str
    run_dir: pathlib.Path
    save_path: pathlib.Path
    script_path: pathlib.Path
    log_path: pathlib.Path
    proc: subprocess.Popen | None = None
    log_fp: object = None
    shot_seq: int = 0
    frozen: bool = False
    meta: dict = field(default_factory=dict)

    @property
    def pid(self) -> int | None:
        return self.proc.pid if self.proc is not None else None

    def alive(self) -> bool:
        return self.proc is not None and self.proc.poll() is None

    def read_log(self, start_offset: int = 0) -> str:
        if not self.log_path.exists():
            return ""
        with self.log_path.open("rb") as fp:
            fp.seek(start_offset)
            return fp.read().decode("utf-8", errors="replace")

    def log_size(self) -> int:
        return self.log_path.stat().st_size if self.log_path.exists() else 0


class Bench:
    """Manages up to 10 headless Linux D2/Median XL clients in a loopback-only namespace."""

    def __init__(self, config: BenchConfig, min_mem_gib: int = MIN_MEM_GIB, port: int = DEFAULT_PORT):
        check_memory(min_mem_gib)
        if not is_loopback_only_netns():
            raise BenchError("Refusing to start: not in a loopback-only network namespace (see ensure_loopback_netns)")
        out, src = config.out_dir.resolve(), config.saves_dir.resolve()
        if out == src or out in src.parents or src in out.parents:
            raise BenchError(f"Refusing to start: output folder {out} and saves folder {src} overlap")
        self.config = config
        self.port = port
        self.clients: dict[str, Client] = {}
        self._closed = False
        self._prev_handlers: dict[int, object] = {}
        self.config.out_dir.mkdir(parents=True, exist_ok=True)
        atexit.register(self.stop_all)
        for sig in (signal.SIGINT, signal.SIGTERM):
            self._prev_handlers[sig] = signal.getsignal(sig)
            signal.signal(sig, self._on_signal)
        self.relay: subprocess.Popen | None = None
        self.recording = config.out_dir / "wire.jsonl"
        if config.record:
            self._start_relay()

    def _start_relay(self) -> None:
        """All connections of this namespace go through relay.py from now on, the host's own client's too."""
        cmd = [sys.executable, str(pathlib.Path(__file__).with_name("relay.py")), str(self.recording), *self.config.relay_args]
        self.relay = subprocess.Popen(cmd, stdout=subprocess.PIPE, text=True)
        if self.relay.stdout.readline() != "ready\n":
            self.stop_all()
            raise BenchError("the relay did not start")

    def stop_relay(self) -> pathlib.Path:
        """Ends the recording once the clients are gone; the file is whole after this."""
        self.relay.terminate()
        if self.relay.wait(timeout=20) != 0:
            raise BenchError(f"the relay ended with {self.relay.returncode}")
        return self.recording

    def _on_signal(self, signum: int, _frame) -> None:
        self.stop_all()
        try:
            net.reset()
        except Exception:
            pass
        raise SystemExit(128 + signum)

    def __enter__(self) -> "Bench":
        return self

    def __exit__(self, *exc) -> None:
        self.stop_all()

    def _active_count(self) -> int:
        return sum(1 for c in self.clients.values() if c.alive())

    def _spawn_process(self, client: Client, seed: int) -> None:
        if self._closed:
            raise BenchError(f"Refusing to start {client.name}: this bench has been stopped")
        if self._active_count() >= MAX_CLIENTS:
            raise BenchError(f"Refusing to start {client.name}: already at max {MAX_CLIENTS} live clients")
        mpq_dir = self.config.data_dir_for(client.game)
        env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY")}
        env.update(
            HOME=str(client.run_dir),
            XDG_DATA_HOME=str(client.run_dir / "data"),
            XDG_CONFIG_HOME=str(client.run_dir / "config"),
            D2_INSTALL_DIR=str(client.run_dir / "data" / "Diablo II"),
            D2_MPQ_DIR=str(mpq_dir),
            D2_POSIX_SCRIPT=str(client.script_path),
            SDL_VIDEO_DRIVER="dummy",
            SDL_AUDIO_DRIVER="dummy",
            SDL_RENDER_DRIVER="software",
            **client.meta.get("env", {}),
        )
        log_fp = client.log_path.open("wb")
        proc = subprocess.Popen(
            [str(self.config.binary), "-nogl", "-ns", "-seed", str(seed)],
            env=env,
            stdout=log_fp,
            stderr=subprocess.STDOUT,
            cwd=str(client.run_dir),
        )
        client.proc = proc
        client.log_fp = log_fp
        client.frozen = False

    def _wait_cond(self, predicate, timeout: float, desc: str, clients: list[Client] | None = None, interval: float = 0.05):
        deadline = time.monotonic() + timeout
        while True:
            val = predicate()
            if val:
                return val
            if clients:
                for c in clients:
                    if not c.alive():
                        rc = c.proc.returncode if c.proc else None
                        tail = c.read_log()[-400:]
                        raise BenchError(f"Client {c.name} exited (rc={rc}) while waiting for {desc}:\n{tail}")
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Timed out after {timeout:.1f}s waiting for {desc}")
            time.sleep(interval)

    def say(self, client: Client, steps: str | list[str]) -> None:
        if isinstance(steps, list):
            text = "\n".join(s.rstrip("\n") for s in steps) + "\n"
        else:
            text = steps if steps.endswith("\n") else steps + "\n"
        with client.script_path.open("a", encoding="ascii") as fp:
            fp.write(text)
            fp.flush()

    def wait_log(self, client: Client, pattern: str, timeout: float = 30.0, start_offset: int = 0, count: int = 1) -> str:
        rx = re.compile(pattern)

        def check():
            txt = client.read_log(start_offset)
            matches = rx.findall(txt)
            return txt if len(matches) >= count else None

        return self._wait_cond(check, timeout, f"log /{pattern}/ (x{count}) on {client.name}", [client])

    def shot(self, client: Client, out_path: str | os.PathLike | None = None, timeout: float = 25.0, as_png: bool = True) -> pathlib.Path:
        """Captures a frame from client and returns once the complete image file is on disk."""
        client.shot_seq += 1
        if out_path is None:
            ext = ".png" if as_png else ".bmp"
            target = client.run_dir / f"shot_{client.shot_seq:03d}{ext}"
        else:
            target = pathlib.Path(out_path).resolve()
            target.parent.mkdir(parents=True, exist_ok=True)

        bmp_path = target.with_suffix(".bmp") if (as_png and target.suffix.lower() != ".bmp") else target
        if bmp_path.exists():
            bmp_path.unlink()
        log_off = client.log_size()
        self.say(client, f"+0 shot {bmp_path}")

        def bmp_complete():
            if not bmp_path.exists():
                return False
            sz = bmp_path.stat().st_size
            if sz < 54:
                return False
            with bmp_path.open("rb") as fp:
                hdr = fp.read(6)
            if len(hdr) < 6 or hdr[:2] != b"BM":
                return False
            expected = struct.unpack_from("<I", hdr, 2)[0]
            return expected > 54 and sz >= expected

        self._wait_cond(
            lambda: (f"shot {bmp_path}" in client.read_log(log_off)) and bmp_complete(),
            timeout,
            f"shot {bmp_path.name} on {client.name}",
            [client],
        )
        if as_png and bmp_path != target:
            with Image.open(bmp_path) as im:
                im.save(target)
            bmp_path.unlink(missing_ok=True)
            return target
        return bmp_path

    def _click_and_wait_change(self, client: Client, x: int, y: int, before_img: pathlib.Path, timeout: float = 15.0) -> pathlib.Path:
        self.say(client, f"+50 click {x} {y}")
        deadline = time.monotonic() + timeout
        tmp = client.run_dir / "_probe.bmp"
        while True:
            got = self.shot(client, tmp, timeout=min(10.0, max(2.0, deadline - time.monotonic())), as_png=False)
            if image_diff_ratio(before_img, got) > 0.05:
                return got
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Screen did not change after click ({x},{y}) on {client.name}")
            time.sleep(0.1)

    def _drive_to_game(self, client: Client, timeout: float = 60.0) -> None:
        """Condition-driven menu navigation from splash screen into host/guest game."""
        # Wait for intro/renderer readiness, then take a frame to confirm window pump is live.
        self.wait_log(client, r"SDLEnsureDevice: Renderer", timeout=min(20.0, timeout))
        self.wait_log(client, r"d2intro640x292\.bik|script .* steps", timeout=min(20.0, timeout))
        s0 = self.shot(client, client.run_dir / "_m0.bmp", timeout=15.0, as_png=False)

        # Splash -> Main Menu (emits first "Disconnect from BNET").
        off = client.log_size()
        self.say(client, "+50 click 465 307")
        self.wait_log(client, r"Disconnect from BNET", timeout=15.0, start_offset=off)
        s1 = self.shot(client, client.run_dir / "_m1.bmp", timeout=15.0, as_png=False)

        # Main Menu -> Other Multiplayer.
        s2 = self._click_and_wait_change(client, 400, 415, s1, timeout=15.0)

        # Other Multiplayer -> TCP/IP Options (emits second "Disconnect from BNET").
        off = client.log_size()
        self.say(client, "+50 click 400 345")
        self.wait_log(client, r"Disconnect from BNET", timeout=15.0, start_offset=off)
        s3 = self.shot(client, client.run_dir / "_m3.bmp", timeout=15.0, as_png=False)

        if client.role == "host":
            self._click_and_wait_change(client, 400, 193, s3, timeout=15.0)
        else:
            self._wait_cond(lambda: tcp_state(self.port)["listening"], timeout=timeout, desc=f"host listening on :{self.port}", clients=[client])
            self._click_and_wait_change(client, 400, 251, s3, timeout=15.0)
            off = client.log_size()
            self.say(client, [f"+50 type {client.addr}", "+200 key Return"])
            self.wait_log(client, r"Client thread close #2", timeout=20.0, start_offset=off)
            self.shot(client, client.run_dir / "_m4.bmp", timeout=15.0, as_png=False)

        # CharSel -> select first character slot and click OK.
        self.say(client, ["+100 click 180 140", "+350 click 690 570"])
        for p in (s0, s1, s2, s3, client.run_dir / "_m4.bmp", client.run_dir / "_probe.bmp"):
            p.unlink(missing_ok=True)

    def wait_ingame(self, client: Client, timeout: float = 45.0) -> pathlib.Path:
        """Waits until client renders the live in-game HUD (not the loading screen)."""
        deadline = time.monotonic() + timeout
        probe = client.run_dir / "_ingame_probe.bmp"
        while True:
            rem = deadline - time.monotonic()
            if rem <= 0:
                raise TimeoutError(f"Client {client.name} did not reach in-game HUD within {timeout:.1f}s")
            got = self.shot(client, probe, timeout=rem, as_png=False)
            if is_ingame_image(got):
                probe.unlink(missing_ok=True)
                return got
            time.sleep(0.15)

    def wait_connected(self, target: int | list[Client] | Client, timeout: float = 45.0) -> dict:
        """Waits until exactly N of this bench's clients each hold a connection, or the given ones are in-game."""
        if isinstance(target, int):
            live = [c for c in self.clients.values() if c.alive()]

            def all_connected():
                st = tcp_state(self.port)
                mine = sum(1 for c in live if c.pid in st["client_pids"])
                return st if mine == target and st["estab_count"] == target else None

            return self._wait_cond(all_connected, timeout, f"{target} connected clients on :{self.port}", live)
        clist = [target] if isinstance(target, Client) else list(target)
        for c in clist:
            self._wait_cond(
                lambda c=c: c.pid in tcp_state(self.port)["client_pids"],
                timeout,
                f"TCP connection for {c.name} (pid={c.pid}) to :{self.port}",
                [c],
            )
            self.wait_ingame(c, timeout=timeout)
        return tcp_state(self.port)

    def start(
        self,
        name: str,
        *,
        role: str = "host",
        game: str = "d2",
        save: str | os.PathLike | None = None,
        addr: str = "127.0.0.1",
        seed: int = 12345,
        wait_ready: bool = True,
        timeout: float = 60.0,
        env: dict[str, str] | None = None,
    ) -> Client:
        """Prepares an isolated client directory, starts the process, and navigates it into the game."""
        if role not in ("host", "guest"):
            raise ValueError(f"role must be 'host' or 'guest', got {role!r}")
        if name in self.clients and self.clients[name].alive():
            raise BenchError(f"Client {name} is already running")

        run_dir = self.config.out_dir / name
        if run_dir.exists():
            shutil.rmtree(run_dir)
        save_dir = run_dir / "data" / "Diablo II" / "Save"
        save_dir.mkdir(parents=True)

        src_save = pathlib.Path(save) if save else find_default_save(self.config.saves_dir, game)
        save_path = save_dir / f"{name}.d2s"
        save_bytes = rename_save_bytes(src_save.read_bytes(), name)
        save_path.write_bytes(save_bytes)

        script_path = run_dir / "script.txt"
        script_path.write_text("", encoding="ascii")
        log_path = run_dir / "log"

        client = Client(
            name=name,
            role=role,
            game=game,
            addr=addr,
            run_dir=run_dir,
            save_path=save_path,
            script_path=script_path,
            log_path=log_path,
            meta={"seed": seed, "start_save": save_bytes, "env": env or {}},
        )
        self.clients[name] = client
        self._spawn_process(client, seed)
        self._drive_to_game(client, timeout=timeout)
        if wait_ready:
            self.wait_connected(client, timeout=timeout)
        return client

    def start_guests_parallel(
        self,
        names: list[str],
        *,
        game: str = "d2",
        saves: list[pathlib.Path | None] | None = None,
        addrs: list[str] | None = None,
        seed: int = 12345,
        timeout: float = 60.0,
    ) -> list[Client]:
        """Starts multiple guests concurrently while still waiting on real per-client conditions."""
        self._wait_cond(lambda: tcp_state(self.port)["listening"], timeout=timeout, desc=f"host listening on :{self.port}")
        busy = [n for n in names if n in self.clients and self.clients[n].alive()]
        if busy or len(set(names)) != len(names):
            raise BenchError(f"Client names already running or given twice: {busy or names}")
        guests: list[Client] = []
        for idx, name in enumerate(names):
            src_save = (saves[idx] if (saves and saves[idx]) else find_default_save(self.config.saves_dir, game))
            addr = addrs[idx] if addrs else f"127.0.0.{idx + 2}"
            run_dir = self.config.out_dir / name
            if run_dir.exists():
                shutil.rmtree(run_dir)
            save_dir = run_dir / "data" / "Diablo II" / "Save"
            save_dir.mkdir(parents=True)
            save_path = save_dir / f"{name}.d2s"
            save_bytes = rename_save_bytes(pathlib.Path(src_save).read_bytes(), name)
            save_path.write_bytes(save_bytes)
            script_path = run_dir / "script.txt"
            script_path.write_text("", encoding="ascii")
            c = Client(
                name=name,
                role="guest",
                game=game,
                addr=addr,
                run_dir=run_dir,
                save_path=save_path,
                script_path=script_path,
                log_path=run_dir / "log",
                meta={"seed": seed, "start_save": save_bytes},
            )
            self.clients[name] = c
            self._spawn_process(c, seed)
            guests.append(c)

        # Advance all guests through each menu stage together on real log/screen conditions.
        for c in guests:
            self.wait_log(c, r"SDLEnsureDevice: Renderer", timeout=20.0)
            self.wait_log(c, r"d2intro640x292\.bik|script .* steps", timeout=20.0)
        for c in guests:
            c.meta["off"] = c.log_size()
            self.say(c, "+50 click 465 307")
        for c in guests:
            self.wait_log(c, r"Disconnect from BNET", timeout=15.0, start_offset=c.meta["off"])
            c.meta["s1"] = self.shot(c, c.run_dir / "_m1.bmp", timeout=15.0, as_png=False)
            self.say(c, "+50 click 400 415")
        for c in guests:
            s1 = c.meta["s1"]
            self._wait_cond(
                lambda c=c, s1=s1: image_diff_ratio(s1, self.shot(c, c.run_dir / "_probe.bmp", timeout=10.0, as_png=False)) > 0.05,
                15.0,
                f"Other Multiplayer on {c.name}",
                [c],
            )
            c.meta["off"] = c.log_size()
            self.say(c, "+50 click 400 345")
        for c in guests:
            self.wait_log(c, r"Disconnect from BNET", timeout=15.0, start_offset=c.meta["off"])
            c.meta["s3"] = self.shot(c, c.run_dir / "_m3.bmp", timeout=15.0, as_png=False)
            self.say(c, "+50 click 400 251")
        for c in guests:
            s3 = c.meta["s3"]
            self._wait_cond(
                lambda c=c, s3=s3: image_diff_ratio(s3, self.shot(c, c.run_dir / "_probe.bmp", timeout=10.0, as_png=False)) > 0.05,
                15.0,
                f"Join IP box on {c.name}",
                [c],
            )
            c.meta["off"] = c.log_size()
            self.say(c, [f"+50 type {c.addr}", "+200 key Return"])
        for c in guests:
            self.wait_log(c, r"Client thread close #2", timeout=25.0, start_offset=c.meta["off"])
            self.say(c, ["+100 click 180 140", "+350 click 690 570"])
        self.wait_connected(guests, timeout=timeout)
        for c in guests:
            for nm in ("_m1.bmp", "_m3.bmp", "_probe.bmp"):
                (c.run_dir / nm).unlink(missing_ok=True)
        return guests

    def freeze(self, client: Client) -> None:
        if not client.alive():
            raise BenchError(f"Cannot freeze {client.name}: not running")
        os.kill(client.proc.pid, signal.SIGSTOP)
        client.frozen = True

    def thaw(self, client: Client) -> None:
        if client.proc is None or client.proc.poll() is not None:
            raise BenchError(f"Cannot thaw {client.name}: not running")
        os.kill(client.proc.pid, signal.SIGCONT)
        client.frozen = False

    def kill(self, client: Client) -> None:
        if client.proc is None:
            return
        pid = client.proc.pid
        if client.proc.poll() is None:
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            client.proc.wait(timeout=5.0)
        client.frozen = False
        if client.log_fp:
            client.log_fp.close()
            client.log_fp = None

    def leave(self, client: Client, timeout: float = 30.0) -> None:
        """Cleanly leaves via Esc -> Save and Exit Game, then exits; fails if no save was written or the exit was unclean."""
        if not client.alive():
            raise BenchError(f"Cannot leave {client.name}: not running")
        off = client.log_size()
        esc_probe = client.run_dir / "_esc.bmp"
        deadline = time.monotonic() + 20.0
        menu_open = False
        while not menu_open:
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Esc menu did not open on {client.name}; last picture {esc_probe}")
            # The first Esc may only close a window or a question of another player, so press again if no menu comes.
            self.say(client, "+0 key Escape")
            again = time.monotonic() + 2.0
            while not menu_open and time.monotonic() < again:
                menu_open = is_esc_menu_image(self.shot(client, esc_probe, timeout=10.0, as_png=False))
        old_save = client.save_path.stat()
        ex, ey = ESC_SAVE_EXIT_XY
        self.say(client, f"+50 click {ex} {ey}")

        # Wait for game disconnect (and for host, server shutdown) so the character save is flushed.
        self._wait_cond(
            lambda: client.pid not in tcp_state(self.port)["client_pids"],
            timeout,
            f"{client.name} disconnecting from :{self.port}",
            [client],
        )
        if client.role == "host":
            self._wait_cond(
                lambda: not tcp_state(self.port)["listening"],
                timeout,
                f"host {client.name} closing :{self.port}",
                [client],
            )
        self.wait_log(client, r"Client thread close", timeout=15.0, start_offset=off)

        # Wait briefly for a frame back on menu so any deferred save write completes, then quit cleanly.
        self.shot(client, client.run_dir / "_post_leave.bmp", timeout=15.0, as_png=False)
        self.say(client, "+50 quit")
        try:
            client.proc.wait(timeout=10.0)
        except subprocess.TimeoutExpired:
            self.kill(client)
            raise BenchError(f"{client.name} did not quit after leaving the game")
        if client.log_fp:
            client.log_fp.close()
            client.log_fp = None
        if client.proc.returncode != 0:
            raise BenchError(f"{client.name} ended with code {client.proc.returncode} after leaving the game")
        new_save = client.save_path.stat()
        if (new_save.st_ino, new_save.st_mtime_ns) == (old_save.st_ino, old_save.st_mtime_ns):
            raise BenchError(f"{client.name} left the game without writing {client.save_path.name}")
        for nm in ("_esc.bmp", "_post_leave.bmp"):
            (client.run_dir / nm).unlink(missing_ok=True)

    def restart_and_join(self, client: Client, addr: str | None = None, timeout: float = 60.0) -> Client:
        """Restarts a killed or exited guest client using its existing save and joins the host again."""
        if client.alive():
            self.kill(client)
        if addr is not None:
            client.addr = addr
        prev_n = client.meta.get("restarts", 0) + 1
        client.meta["restarts"] = prev_n
        if client.log_path.exists():
            client.log_path.rename(client.run_dir / f"log.{prev_n}")
        if client.script_path.exists():
            client.script_path.rename(client.run_dir / f"script.{prev_n}.txt")
        client.script_path.write_text("", encoding="ascii")
        self._spawn_process(client, client.meta.get("seed", 12345))
        self._drive_to_game(client, timeout=timeout)
        self.wait_connected(client, timeout=timeout)
        return client

    def client_port(self, client: Client) -> int | None:
        """Returns the client's local ephemeral TCP port connected to the host, if connected."""
        if not client.pid:
            return None
        eps = tcp_state(self.port)["client_pids"].get(client.pid, [])
        if not eps:
            return None
        local_ep = eps[0][0]
        return int(local_ep.rsplit(":", 1)[1])

    def stop_all(self) -> None:
        """Stops and reaps only processes started by this Bench instance."""
        if self._closed:
            return
        self._closed = True
        for c in list(self.clients.values()):
            if c.proc is None:
                continue
            pid = c.proc.pid
            if c.proc.poll() is None:
                try:
                    os.kill(pid, signal.SIGCONT)
                except ProcessLookupError:
                    pass
                try:
                    os.kill(pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass
        deadline = time.monotonic() + 2.0
        for c in list(self.clients.values()):
            if c.proc is None:
                continue
            rem = max(0.05, deadline - time.monotonic())
            if c.proc.poll() is None:
                try:
                    c.proc.wait(timeout=rem)
                except subprocess.TimeoutExpired:
                    try:
                        os.kill(c.proc.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    try:
                        c.proc.wait(timeout=3.0)
                    except subprocess.TimeoutExpired:
                        pass
            if c.log_fp:
                try:
                    c.log_fp.close()
                except Exception:
                    pass
                c.log_fp = None
        if self.relay is not None and self.relay.poll() is None:
            self.relay.terminate()
            try:
                self.relay.wait(timeout=10.0)
            except subprocess.TimeoutExpired:
                self.relay.kill()
                self.relay.wait()


def _main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Start N headless D2/Median XL clients in a loopback-only netns.")
    add_common_args(parser)
    parser.add_argument("-n", "--clients", type=int, default=2, choices=range(1, 9), help="Number of clients (1..8)")
    parser.add_argument("--game", choices=("d2", "median"), default="d2", help="Game variant")
    parser.add_argument("--delay-ms", type=float, default=0.0, help="Loopback netem delay per packet in ms")
    parser.add_argument("--loss-pct", type=float, default=0.0, help="Loopback netem packet loss percentage")
    parser.add_argument("--hold", type=float, default=2.0, help="Seconds to hold once all clients are connected")
    args = parser.parse_args(argv)

    try:
        cfg = BenchConfig.from_args(args, need_games=(args.game,))
    except BenchSkipped as exc:
        print(exc)
        return SKIP_EXIT_CODE

    ensure_loopback_netns([__file__, *argv])
    names = ["Hosta", "Joinb", "Joinc", "Joind", "Joine", "Joinf", "Joing", "Joinh"][:args.clients]
    (cfg.out_dir / "bench_result.json").unlink(missing_ok=True)
    with Bench(cfg) as b:
        if args.delay_ms > 0 or args.loss_pct > 0:
            net.apply(delay_ms=args.delay_ms, loss_pct=args.loss_pct)
            net.verify_effect(delay_ms=args.delay_ms, loss_pct=args.loss_pct)
        try:
            host = b.start(names[0], role="host", game=args.game)
            if len(names) > 1:
                b.start_guests_parallel(names[1:], game=args.game)
            st = b.wait_connected(len(names))
            shots = {nm: str(b.shot(b.clients[nm], cfg.out_dir / f"{nm}.png")) for nm in names}
            if args.hold > 0:
                time.sleep(args.hold)
            for nm in reversed(names):
                b.leave(b.clients[nm])
            summary = {"game": args.game, "clients": names, "connected": st["estab_count"], "shots": shots}
            (cfg.out_dir / "bench_result.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
            print(json.dumps(summary))
        finally:
            net.reset()
    return 0


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
