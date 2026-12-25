#!/usr/bin/env python3
"""Headless multiplayer test bench for Diablo II / Median XL in a loopback-only netns."""

import argparse
import atexit
from dataclasses import dataclass, field
import fcntl
import json
import os
import pathlib
import re
import resource
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time

from PIL import Image

import disk
import items
import net

MAX_CLIENTS = 10
MIN_MEM_GIB = 12
SKIP_EXIT_CODE = 77
NOT_PROVEN_EXIT_CODE = 3
DEFAULT_PORT = 4000
ESC_SAVE_EXIT_XY = (400, 260)
CLK_TCK = os.sysconf("SC_CLK_TCK")
PLAYER_NAME_RE = re.compile(r"^[A-Za-z][A-Za-z0-9_-]{1,14}$")
BENCH_MARKER = ".d2bench-owned"
LOCK_FILE = ".d2bench.lock"
MEM_LIMIT_MB = 4000
MEM_LIMIT_BYTES = 4000 * 1000 * 1000


def validate_player_name(name: str) -> str:
    """Rejects path traversal, absolute paths, and invalid character names before touching disk."""
    if not isinstance(name, str) or not PLAYER_NAME_RE.fullmatch(name):
        raise ValueError(f"Invalid player name {name!r}; must match {PLAYER_NAME_RE.pattern}")
    return name


def _has_mount_at_or_below(path: pathlib.Path) -> bool:
    prefix = os.path.realpath(path).rstrip("/") + "/"
    return any((m + "/").startswith(prefix) for m in disk.mount_points())


def safe_remove_bench_dir(out_dir: pathlib.Path, target: pathlib.Path) -> None:
    """Deletes target only if it lies directly inside out_dir, has BENCH_MARKER, and has no mounts below it."""
    if not target.exists() and not target.is_symlink():
        return
    if target.is_symlink():
        raise BenchError(f"Refusing to delete symlink {target}")
    if target.parent.resolve() != out_dir.resolve():
        raise BenchError(f"Refusing to delete {target}: not directly inside {out_dir}")
    if not (target / BENCH_MARKER).is_file():
        raise BenchError(f"Refusing to delete {target}: missing bench marker {BENCH_MARKER}")
    if _has_mount_at_or_below(target):
        raise BenchError(f"Refusing to delete {target}: active mount exists at or below it")
    shutil.rmtree(target)


def acquire_out_lock(out_dir: pathlib.Path) -> int:
    """Takes a non-blocking exclusive flock on out_dir/.d2bench.lock so two runs cannot share --out."""
    out_dir.mkdir(parents=True, exist_ok=True)
    lock_path = out_dir / LOCK_FILE
    fd = os.open(lock_path, os.O_RDWR | os.O_CREAT, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError as exc:
        try:
            holder = os.pread(fd, 64, 0).decode("ascii", errors="replace").strip()
        except OSError:
            holder = ""
        os.close(fd)
        raise OutLockError(f"Output folder {out_dir} is locked by another bench run ({holder or 'busy'})") from exc
    os.ftruncate(fd, 0)
    os.pwrite(fd, f"pid={os.getpid()}\n".encode("ascii"), 0)
    return fd


def release_out_lock(fd: int | None) -> None:
    if fd is None:
        return
    try:
        fcntl.flock(fd, fcntl.LOCK_UN)
    except OSError:
        pass
    try:
        os.close(fd)
    except OSError:
        pass


def is_asan_binary(program: str | os.PathLike) -> bool:
    p = shutil.which(str(program)) or str(program)
    try:
        with open(p, "rb") as fp:
            while chunk := fp.read(1 << 20):
                if b"__asan_init" in chunk:
                    return True
    except OSError:
        return False
    return False


def limited_env(base_env: dict[str, str] | None = None) -> dict[str, str]:
    """Sets ASAN_OPTIONS hard_rss_limit_mb=4000 without overwriting other options."""
    env = dict(os.environ if base_env is None else base_env)
    asan = env.get("ASAN_OPTIONS", "")
    if "hard_rss_limit_mb=" not in asan:
        env["ASAN_OPTIONS"] = f"{asan}:hard_rss_limit_mb={MEM_LIMIT_MB}" if asan else f"hard_rss_limit_mb={MEM_LIMIT_MB}"
    return env


def limit_preexec(program: str | os.PathLike):
    """Returns a preexec_fn applying a 4 GB RLIMIT_AS for non-ASan programs."""
    if is_asan_binary(program):
        return None

    def _apply():
        try:
            soft, hard = resource.getrlimit(resource.RLIMIT_AS)
            lim = MEM_LIMIT_BYTES if hard == resource.RLIM_INFINITY else min(MEM_LIMIT_BYTES, hard)
            resource.setrlimit(resource.RLIMIT_AS, (lim, lim if hard == resource.RLIM_INFINITY else hard))
        except (OSError, ValueError):
            pass

    return _apply


def run_limited(
    cmd: list[str],
    *,
    env: dict[str, str] | None = None,
    timeout: float = 60.0,
    cwd: str | os.PathLike | None = None,
) -> subprocess.CompletedProcess:
    """Runs cmd in its own session with 4 GB memory limit and kills the whole process group on timeout."""
    proc = subprocess.Popen(
        cmd,
        env=limited_env(env),
        preexec_fn=limit_preexec(cmd[0]),
        start_new_session=True,
        cwd=str(cwd) if cwd else None,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    try:
        out, err = proc.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        proc.wait()
        raise
    return subprocess.CompletedProcess(cmd, proc.returncode, out, err)


def pick_saves(saves_dir: pathlib.Path, game: str, count: int) -> list[pathlib.Path]:
    found = sorted((saves_dir / game).glob("*.d2s"))
    if not found:
        raise BenchError(f"No .d2s files found in {saves_dir / game}")
    return [found[i % len(found)] for i in range(count)]


def serialize_item_diff(diff: dict) -> dict:
    def fmt_key(k):
        return [k[0], None if k[1] is None else f"0x{k[1]:08x}"]

    def fmt_val(v):
        if isinstance(v, (list, tuple)):
            return [fmt_val(x) for x in v]
        if isinstance(v, dict):
            return {str(k): fmt_val(val) for k, val in v.items()}
        return v

    return {
        "ok": diff["ok"],
        "lost": [{**e, "item": fmt_key(e["item"])} for e in diff["lost"]],
        "doubled": [{**e, "item": fmt_key(e["item"])} for e in diff["doubled"]],
        "moved": [{**e, "item": fmt_key(e["item"])} for e in diff["moved"]],
        "changed": [{**e, "item": fmt_key(e["item"]), "what": fmt_val(e["what"])} for e in diff.get("changed", [])],
        "amounts": diff["amounts"],
        "ambiguous": [fmt_key(k) for k in diff["ambiguous"]],
    }


class BenchError(RuntimeError):
    """Raised on bench operational failures."""


class OutLockError(BenchError):
    """Raised when --out is already locked by another running bench."""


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
    return net.is_loopback_only()


def ensure_loopback_netns(argv: list[str] | None = None, *, mount: bool = False) -> None:
    """Re-executes inside unshare -rmnp --fork --mount-proc --kill-child so SIGKILL/SIGHUP leaves no games."""
    in_pidns = os.getpid() == 1 or os.environ.get("_D2BENCH_PIDNS") == "1"
    need_mount = mount and os.environ.get("_D2BENCH_MOUNTNS") != "1"
    if is_loopback_only_netns() and in_pidns and not need_mount:
        return
    if os.environ.get("_D2BENCH_NETNS") == "1" and in_pidns and not need_mount:
        raise BenchError("unshare did not give a loopback-only network namespace")
    cmd_argv = sys.argv if argv is None else argv
    env = dict(os.environ)
    env["_D2BENCH_NETNS"] = "1"
    env["_D2BENCH_MOUNTNS"] = "1"
    env["_D2BENCH_PIDNS"] = "1"
    # Ensure SIGHUP terminates unshare even if inherited as SIG_IGN, triggering --kill-child.
    signal.signal(signal.SIGHUP, signal.SIG_DFL)
    os.execvpe(
        "unshare",
        [
            "unshare", "-rmnp", "--fork", "--mount-proc", "--kill-child",
            "/bin/sh", "-c", 'ip link set lo up && exec "$@"', "_", sys.executable, *cmd_argv,
        ],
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
    mod_dir: pathlib.Path | None = None

    def data_dir_for(self, game: str) -> pathlib.Path:
        if self.mod_dir is not None:
            return self.mod_dir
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


def _bmp_complete(path: pathlib.Path) -> bool:
    if not path.exists():
        return False
    sz = path.stat().st_size
    if sz < 54:
        return False
    with path.open("rb") as fp:
        hdr = fp.read(6)
    if len(hdr) < 6 or hdr[:2] != b"BM":
        return False
    expected = struct.unpack_from("<I", hdr, 2)[0]
    return expected > 54 and sz >= expected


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
    small_disk: disk.SmallDisk | None = None
    data_root: pathlib.Path | None = None
    private_dir: pathlib.Path | None = None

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
        self._out_lock_fd: int | None = None
        self.config.out_dir.mkdir(parents=True, exist_ok=True)
        self._out_lock_fd = acquire_out_lock(self.config.out_dir)
        atexit.register(self.stop_all)
        for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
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
        data_root = client.data_root or client.run_dir
        priv_dir = client.private_dir or (data_root / "private")
        priv_dir.mkdir(parents=True, exist_ok=True)
        env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY")}
        env.update(
            HOME=str(client.run_dir),
            XDG_DATA_HOME=str(data_root / "data"),
            XDG_CONFIG_HOME=str(data_root / "config"),
            D2_INSTALL_DIR=str(data_root / "data" / "Diablo II"),
            D2_WIFI_PRIVATE=str(priv_dir),
            D2_MPQ_DIR=str(mpq_dir),
            D2_POSIX_SCRIPT=str(client.script_path),
            SDL_VIDEO_DRIVER="dummy",
            SDL_AUDIO_DRIVER="dummy",
            SDL_RENDER_DRIVER="software",
            **client.meta.get("env", {}),
        )
        env = limited_env(env)
        log_fp = client.log_path.open("wb")
        client.meta.pop("died_at", None)
        proc = subprocess.Popen(
            [str(client.meta.get("binary", self.config.binary)), "-nogl", "-ns", "-seed", str(seed), *client.meta.get("args", ())],
            env=env,
            preexec_fn=limit_preexec(self.config.binary),
            stdout=log_fp,
            stderr=subprocess.STDOUT,
            cwd=str(client.run_dir),
        )
        client.proc = proc
        client.log_fp = log_fp
        client.frozen = False

        def _watch_exit(c: Client = client, p: subprocess.Popen = proc) -> None:
            p.wait()
            if c.proc is p:
                c.meta.setdefault("died_at", time.monotonic())

        threading.Thread(target=_watch_exit, daemon=True).start()

    def _wait_cond(self, predicate, timeout: float, desc: str, clients: list[Client] | None = None, interval: float = 0.05):
        deadline = time.monotonic() + timeout
        while True:
            val = predicate()
            if val:
                return val
            if clients:
                # Track death timestamps across all clients so the process that died first is reported first.
                now_t = time.monotonic()
                watch = list(clients) + [c for c in self.clients.values() if c not in clients and c.proc is not None and not c.meta.get("expected_dead")]
                dead = []
                for c in watch:
                    if not c.alive():
                        rc = c.proc.returncode if c.proc else None
                        c.meta.setdefault("died_at", now_t)
                        if c.meta.get("may_die_by_kill") and rc in (-signal.SIGKILL, 128 + signal.SIGKILL):
                            continue
                        dead.append(c)
                if dead:
                    dead.sort(key=lambda c: c.meta.get("died_at", now_t))
                    parts = []
                    for c in dead:
                        rc = c.proc.returncode if c.proc else None
                        tail = c.read_log()[-200:].strip()
                        parts.append(f"{c.name} (rc={rc}): {tail}")
                    exc = BenchError(f"Client(s) exited while waiting for {desc}: " + " | ".join(parts))
                    exc.player = dead[0].name
                    raise exc
            if time.monotonic() >= deadline:
                exc = TimeoutError(f"Timed out after {timeout:.1f}s waiting for {desc}")
                if clients:
                    exc.player = clients[0].name
                raise exc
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

        self._wait_cond(
            lambda: (f"shot {bmp_path}" in client.read_log(log_off)) and _bmp_complete(bmp_path),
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
        self.wait_ingame_parallel(clist, timeout=timeout)
        return tcp_state(self.port)

    def wait_ingame_parallel(self, clients: list[Client], timeout: float = 45.0) -> None:
        """Waits until every client in clients renders the live in-game HUD, probing concurrently."""
        pending = list(clients)
        deadline = time.monotonic() + timeout
        while pending:
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Clients {[c.name for c in pending]} did not reach in-game HUD within {timeout:.1f}s")
            probes: list[tuple[Client, pathlib.Path, int]] = []
            for c in pending:
                if not c.alive():
                    rc = c.proc.returncode if c.proc else None
                    raise BenchError(f"Client {c.name} exited (rc={rc}) while waiting for in-game HUD:\n{c.read_log()[-400:]}")
                p = c.run_dir / "_ingame_probe.bmp"
                p.unlink(missing_ok=True)
                off = c.log_size()
                self.say(c, f"+0 shot {p}")
                probes.append((c, p, off))
            still: list[Client] = []
            for c, p, off in probes:
                rem = max(1.0, deadline - time.monotonic())
                self._wait_cond(
                    lambda c=c, p=p, off=off: (f"shot {p}" in c.read_log(off)) and _bmp_complete(p),
                    rem,
                    f"in-game probe on {c.name}",
                    [c],
                )
                if is_ingame_image(p):
                    p.unlink(missing_ok=True)
                else:
                    still.append(c)
            pending = still
            if pending:
                time.sleep(0.1)

    def _prepare_client(
        self,
        name: str,
        *,
        role: str,
        game: str,
        save: str | os.PathLike | None,
        addr: str,
        seed: int,
        env: dict[str, str] | None = None,
        disk_bytes: int | None = None,
    ) -> Client:
        validate_player_name(name)
        run_dir = self.config.out_dir / name
        safe_remove_bench_dir(self.config.out_dir, run_dir)
        run_dir.mkdir(parents=True)
        (run_dir / BENCH_MARKER).write_text(f"pid={os.getpid()}\nname={name}\n", encoding="ascii")
        sd: disk.SmallDisk | None = None
        if disk_bytes is not None:
            data_root = run_dir / "disk"
            sd = disk.mount_small_fs(data_root, disk_bytes)
        else:
            data_root = run_dir
        save_dir = data_root / "data" / "Diablo II" / "Save"
        save_dir.mkdir(parents=True)
        private_dir = data_root / "private"
        private_dir.mkdir(parents=True)
        src_save = pathlib.Path(save) if save else find_default_save(self.config.saves_dir, game)
        save_path = save_dir / f"{name}.d2s"
        save_bytes = rename_save_bytes(src_save.read_bytes(), name)
        save_path.write_bytes(save_bytes)
        script_path = run_dir / "script.txt"
        script_path.write_text("", encoding="ascii")
        client = Client(
            name=name,
            role=role,
            game=game,
            addr=addr,
            run_dir=run_dir,
            save_path=save_path,
            script_path=script_path,
            log_path=run_dir / "log",
            meta={"seed": seed, "start_save": save_bytes, "env": dict(env or {})},
            small_disk=sd,
            data_root=data_root,
            private_dir=private_dir,
        )
        self.clients[name] = client
        return client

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
        disk_bytes: int | None = None,
    ) -> Client:
        """Prepares an isolated client directory, starts the process, and navigates it into the game."""
        if role not in ("host", "guest"):
            raise ValueError(f"role must be 'host' or 'guest', got {role!r}")
        if name in self.clients and self.clients[name].alive():
            raise BenchError(f"Client {name} is already running")
        client = self._prepare_client(name, role=role, game=game, save=save, addr=addr, seed=seed, env=env, disk_bytes=disk_bytes)
        self._spawn_process(client, seed)
        self._drive_to_game(client, timeout=timeout)
        if wait_ready:
            self.wait_connected(client, timeout=timeout)
        return client

    def start_all_players(self, specs: list[dict], *, game: str = "d2", seed: int = 12345, timeout: float = 60.0) -> list[Client]:
        """Starts host and all guests in parallel so 2 players finish well under 30s and 8 under 120s."""
        names = [s["name"] for s in specs]
        busy = [n for n in names if n in self.clients and self.clients[n].alive()]
        if busy or len(set(names)) != len(names):
            raise BenchError(f"Client names already running or duplicated: {busy or names}")
        all_clients: list[Client] = []
        for idx, sp in enumerate(specs):
            role = sp.get("role", "host" if idx == 0 else "guest")
            addr = sp.get("addr", "127.0.0.1" if role == "host" else f"127.0.0.{idx + 1}")
            c = self._prepare_client(
                sp["name"],
                role=role,
                game=sp.get("game", game),
                save=sp.get("save"),
                addr=addr,
                seed=sp.get("seed", seed),
                env=sp.get("env"),
                disk_bytes=sp.get("disk_bytes"),
            )
            self._spawn_process(c, sp.get("seed", seed))
            all_clients.append(c)

        hosts = [c for c in all_clients if c.role == "host"]
        guests = [c for c in all_clients if c.role == "guest"]

        for c in all_clients:
            self.wait_log(c, r"SDLEnsureDevice: Renderer", timeout=20.0)
            self.wait_log(c, r"d2intro640x292\.bik|script .* steps", timeout=20.0)
        for c in all_clients:
            c.meta["off"] = c.log_size()
            self.say(c, "+30 click 465 307")
        for c in all_clients:
            self.wait_log(c, r"Disconnect from BNET", timeout=15.0, start_offset=c.meta["off"])
            c.meta["s1"] = self.shot(c, c.run_dir / "_m1.bmp", timeout=15.0, as_png=False)
            self.say(c, "+30 click 400 415")
        for c in all_clients:
            s1 = c.meta["s1"]
            self._wait_cond(
                lambda c=c, s1=s1: image_diff_ratio(s1, self.shot(c, c.run_dir / "_probe.bmp", timeout=10.0, as_png=False)) > 0.05,
                15.0,
                f"Other Multiplayer on {c.name}",
                [c],
            )
            c.meta["off"] = c.log_size()
            self.say(c, "+30 click 400 345")
        for c in all_clients:
            self.wait_log(c, r"Disconnect from BNET", timeout=15.0, start_offset=c.meta["off"])
            c.meta["s3"] = self.shot(c, c.run_dir / "_m3.bmp", timeout=15.0, as_png=False)

        # Hosts enter immediately while guests wait at TCP/IP Options for the port to listen.
        for h in hosts:
            self.say(h, "+30 click 400 193")
        for h in hosts:
            s3 = h.meta["s3"]
            self._wait_cond(
                lambda h=h, s3=s3: image_diff_ratio(s3, self.shot(h, h.run_dir / "_probe.bmp", timeout=10.0, as_png=False)) > 0.05,
                15.0,
                f"CharSel on host {h.name}",
                [h],
            )
            self.say(h, ["+60 click 180 140", "+260 click 690 570"])

        if guests:
            self._wait_cond(lambda: tcp_state(self.port)["listening"], timeout=timeout, desc=f"host listening on :{self.port}", clients=hosts)
            for g in guests:
                self.say(g, "+30 click 400 251")
            for g in guests:
                s3 = g.meta["s3"]
                self._wait_cond(
                    lambda g=g, s3=s3: image_diff_ratio(s3, self.shot(g, g.run_dir / "_probe.bmp", timeout=10.0, as_png=False)) > 0.05,
                    15.0,
                    f"Join IP box on {g.name}",
                    [g],
                )
                g.meta["off"] = g.log_size()
                self.say(g, [f"+30 type {g.addr}", "+150 key Return"])
            for g in guests:
                self.wait_log(g, r"Client thread close #2", timeout=25.0, start_offset=g.meta["off"])
                self.say(g, ["+60 click 180 140", "+260 click 690 570"])

        self.wait_connected(all_clients, timeout=timeout)
        for c in all_clients:
            for nm in ("_m1.bmp", "_m3.bmp", "_probe.bmp"):
                (c.run_dir / nm).unlink(missing_ok=True)
        return all_clients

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
            validate_player_name(name)
            src_save = (saves[idx] if (saves and saves[idx]) else find_default_save(self.config.saves_dir, game))
            addr = addrs[idx] if addrs else f"127.0.0.{idx + 2}"
            c = self._prepare_client(name, role="guest", game=game, save=src_save, addr=addr, seed=seed)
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
        # Kill env applies only to the original process, never after a restart.
        client.meta.setdefault("env", {}).pop("D2_WIFI_KILL", None)
        client.meta["expected_dead"] = False
        self._spawn_process(client, client.meta.get("seed", 12345))
        self._drive_to_game(client, timeout=timeout)
        self.wait_connected(client, timeout=timeout)
        return client

    def _client_killed_as_requested(self, client: Client) -> bool:
        return bool(
            client.meta.get("may_die_by_kill")
            and not client.alive()
            and client.proc is not None
            and client.proc.returncode in (-signal.SIGKILL, 128 + signal.SIGKILL)
        )

    def leave_parallel(self, clients: list[Client], timeout: float = 30.0) -> dict[str, dict]:
        """Cleanly leaves multiple clients concurrently; a player with --kill may die by SIGKILL while others finish."""
        now_t = time.monotonic()
        watch = list(clients) + [
            c for c in self.clients.values()
            if c not in clients and c.proc is not None and not c.meta.get("expected_dead")
        ]
        unexpected_dead = []
        for c in watch:
            if not c.alive() and not c.meta.get("expected_dead") and not self._client_killed_as_requested(c):
                c.meta.setdefault("died_at", now_t)
                unexpected_dead.append(c)
        if unexpected_dead:
            unexpected_dead.sort(key=lambda c: c.meta.get("died_at", now_t))
            parts = [f"{c.name} (rc={c.proc.returncode if c.proc else None})" for c in unexpected_dead]
            exc = BenchError("Client(s) exited before leaving: " + ", ".join(parts))
            exc.player = unexpected_dead[0].name
            raise exc

        info: dict[str, dict] = {}
        live: list[Client] = []
        for c in clients:
            if not c.alive():
                rc = c.proc.returncode if c.proc else None
                info[c.name] = {
                    "exit_code": rc,
                    "save_modified": False,
                    "left_properly": False,
                    "save_attempt_seen": False,
                    "error": None if self._client_killed_as_requested(c) else f"{c.name} was already dead before leaving (rc={rc})",
                }
            else:
                live.append(c)
        now_esc = time.monotonic()
        for c in live:
            c.meta["leave_off"] = c.log_size()
            c.meta["old_save_stat"] = c.save_path.stat() if c.save_path.exists() else None
            self.say(c, "+0 key Escape")
            c.meta["esc_sent_at"] = now_esc
        deadline = time.monotonic() + 20.0
        pending = list(live)
        leaving: list[Client] = []
        while pending:
            if time.monotonic() >= deadline:
                exc = TimeoutError(f"Esc menu did not open on {[c.name for c in pending]}")
                exc.player = pending[0].name
                raise exc
            still = []
            for c in pending:
                if self._client_killed_as_requested(c):
                    info[c.name] = {"exit_code": c.proc.returncode, "save_modified": False, "left_properly": False, "save_attempt_seen": False, "error": None}
                    continue
                esc_probe = c.run_dir / "_esc.bmp"
                try:
                    esc_open = is_esc_menu_image(self.shot(c, esc_probe, timeout=10.0, as_png=False))
                except TimeoutError:
                    if not self._client_killed_as_requested(c):
                        raise
                    still.append(c)
                    continue
                if esc_open:
                    ex, ey = ESC_SAVE_EXIT_XY
                    self.say(c, f"+30 click {ex} {ey}")
                    leaving.append(c)
                else:
                    # Wait 1.5s after each Escape before re-pressing so we never toggle an opening menu closed.
                    if time.monotonic() - c.meta.get("esc_sent_at", 0.0) >= 1.5:
                        self.say(c, "+0 key Escape")
                        c.meta["esc_sent_at"] = time.monotonic()
                    still.append(c)
            pending = still
            if pending:
                time.sleep(0.1)

        quit_sent: list[Client] = []
        for c in leaving:
            self._wait_cond(
                lambda c=c: self._client_killed_as_requested(c) or (c.pid not in tcp_state(self.port)["client_pids"]),
                timeout,
                f"{c.name} disconnecting from :{self.port}",
                [c],
            )
            if self._client_killed_as_requested(c):
                info[c.name] = {"exit_code": c.proc.returncode, "save_modified": False, "left_properly": False, "save_attempt_seen": False, "error": None}
                continue
            if c.role == "host":
                self._wait_cond(
                    lambda: not tcp_state(self.port)["listening"],
                    timeout,
                    f"host {c.name} closing :{self.port}",
                    [c],
                )
            self._wait_cond(
                lambda c=c: self._client_killed_as_requested(c) or bool(re.search(r"Client thread close", c.read_log(c.meta["leave_off"]))),
                15.0,
                f"Client thread close on {c.name}",
                [c],
            )
            if self._client_killed_as_requested(c):
                info[c.name] = {"exit_code": c.proc.returncode, "save_modified": False, "left_properly": False, "save_attempt_seen": False, "error": None}
                continue
            self._wait_cond(
                lambda c=c: self._client_killed_as_requested(c) or bool(re.search(r"Disconnect from BNET", c.read_log(c.meta["leave_off"]))),
                15.0,
                f"Disconnect from BNET on {c.name}",
                [c],
            )
            if self._client_killed_as_requested(c):
                info[c.name] = {"exit_code": c.proc.returncode, "save_modified": False, "left_properly": False, "save_attempt_seen": False, "error": None}
                continue
            c.meta["expected_dead"] = True
            self.say(c, "+0 quit")
            quit_sent.append(c)

        for c in quit_sent:
            try:
                c.proc.wait(timeout=10.0)
            except subprocess.TimeoutExpired:
                self.kill(c)
                info[c.name] = {
                    "exit_code": -9,
                    "save_modified": False,
                    "left_properly": False,
                    "save_attempt_seen": False,
                    "error": "did not quit after leaving",
                }
                continue
            if c.log_fp:
                c.log_fp.close()
                c.log_fp = None
            old_st = c.meta.get("old_save_stat")
            new_st = c.save_path.stat() if c.save_path.exists() else None
            modified = bool(
                old_st and new_st and (new_st.st_ino, new_st.st_mtime_ns) != (old_st.st_ino, old_st.st_mtime_ns)
            )
            # No save-failure log line exists yet before P7; never guess from generic substrings.
            info[c.name] = {
                "exit_code": c.proc.returncode,
                "save_modified": modified,
                "left_properly": c.proc.returncode == 0,
                "save_attempt_seen": False,
                "error": None,
            }
            for nm in ("_esc.bmp", "_post_leave.bmp"):
                (c.run_dir / nm).unlink(missing_ok=True)
        return info

    def sample_memory(self, client: Client) -> dict | None:
        """Reads RSS, PSS, and Private_Dirty in MiB from /proc/<pid>/smaps_rollup."""
        if not client.alive() or not client.pid:
            return None
        try:
            text = pathlib.Path(f"/proc/{client.pid}/smaps_rollup").read_text(encoding="ascii")
        except OSError:
            return None
        out = {}
        for key in ("Rss", "Pss", "Private_Dirty"):
            m = re.search(key + r":\s+(\d+)", text)
            if m:
                out[key.lower() + "_mb"] = round(int(m.group(1)) / 1024.0, 2)
        return out

    def sample_threads(self, client: Client) -> dict[str, float]:
        """Reads cumulative CPU seconds per thread from /proc/<pid>/task/*/stat."""
        if not client.alive() or not client.pid:
            return {}
        out: dict[str, float] = {}
        task_dir = pathlib.Path(f"/proc/{client.pid}/task")
        try:
            tids = os.listdir(task_dir)
        except OSError:
            return {}
        for tid in tids:
            try:
                raw = (task_dir / tid / "stat").read_text(encoding="utf-8", errors="replace")
                lpar = raw.index("(")
                rpar = raw.rindex(")")
                tname = raw[lpar + 1:rpar]
                fields = raw[rpar + 2:].split()
                out[f"{tid}:{tname}"] = (int(fields[11]) + int(fields[12])) / CLK_TCK
            except (OSError, ValueError, IndexError):
                continue
        return out

    def count_visible_players(self, client: Client) -> int:
        """Counts PLAYER units visible in client memory via hands.Hands; raises BenchError on failure."""
        if not client.alive():
            raise BenchError(f"Cannot inspect visible players: {client.name} is not running")
        try:
            import hands
            h = hands.Hands(self, client)
            return len(h.units(hands.PLAYER))
        except Exception as exc:
            raise BenchError(f"Failed to read visible players from {client.name} memory: {exc}") from exc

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
        for c in list(self.clients.values()):
            if c.small_disk is not None:
                try:
                    c.small_disk.unmount()
                except Exception:
                    pass
                c.small_disk = None
        for sig, prev in list(self._prev_handlers.items()):
            try:
                signal.signal(sig, prev)
            except Exception:
                pass
        self._prev_handlers.clear()
        release_out_lock(self._out_lock_fd)
        self._out_lock_fd = None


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
