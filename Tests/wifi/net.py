#!/usr/bin/env python3
"""Loopback traffic shaping via tc netem inside an isolated network namespace."""

from dataclasses import dataclass
import ipaddress
import re
import socket
import statistics
import subprocess
import sys
import threading
import time

DEFAULT_DEV = "lo"


class NetError(RuntimeError):
    """Raised when tc netem configuration or verification fails."""


@dataclass(frozen=True)
class TcQdisc:
    kind: str
    handle: str
    parent: str
    delay_ms: float | None = None
    jitter_ms: float | None = None
    loss_pct: float | None = None


@dataclass(frozen=True)
class PingStats:
    transmitted: int
    received: int
    loss_pct: float
    min_ms: float | None = None
    avg_ms: float | None = None
    max_ms: float | None = None


def _parse_time_ms(value: str, unit: str) -> float:
    num = float(value)
    if unit == "s":
        return num * 1000.0
    if unit == "ms":
        return num
    if unit == "us":
        return num / 1000.0
    raise ValueError(f"Unknown time unit: {unit}")


def parse_tc_qdisc(text: str) -> list[TcQdisc]:
    """Parses `tc qdisc show dev <dev>` output into structured TcQdisc entries."""
    out: list[TcQdisc] = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line.startswith("qdisc "):
            continue
        m = re.match(r"^qdisc\s+(\S+)\s+(\S+)\s+(root|parent\s+\S+)(.*)$", line)
        if not m:
            continue
        kind, handle, parent, rest = m.group(1), m.group(2), m.group(3), m.group(4)
        delay_ms = None
        jitter_ms = None
        loss_pct = None
        dm = re.search(r"\bdelay\s+([0-9.]+)(us|ms|s)(?:\s+([0-9.]+)(us|ms|s))?", rest)
        if dm:
            delay_ms = _parse_time_ms(dm.group(1), dm.group(2))
            if dm.group(3):
                jitter_ms = _parse_time_ms(dm.group(3), dm.group(4))
        lm = re.search(r"\bloss\s+([0-9.]+)%", rest)
        if lm:
            loss_pct = float(lm.group(1))
        out.append(TcQdisc(kind=kind, handle=handle, parent=parent, delay_ms=delay_ms, jitter_ms=jitter_ms, loss_pct=loss_pct))
    return out


def parse_ping_output(text: str) -> PingStats:
    """Parses Linux iputils `ping` summary lines into PingStats."""
    pm = re.search(r"(\d+)\s+packets transmitted,\s+(\d+)\s+received.*?([0-9.]+)%\s+packet loss", text)
    if not pm:
        raise NetError(f"Could not parse ping summary: {text!r}")
    tx = int(pm.group(1))
    rx = int(pm.group(2))
    loss = float(pm.group(3))
    rm = re.search(r"rtt min/avg/max/mdev\s*=\s*([0-9.]+)/([0-9.]+)/([0-9.]+)/", text)
    if rm:
        return PingStats(tx, rx, loss, float(rm.group(1)), float(rm.group(2)), float(rm.group(3)))
    return PingStats(tx, rx, loss)


def build_netem_params(delay_ms: float = 0.0, jitter_ms: float = 0.0, loss_pct: float = 0.0) -> list[str]:
    """Builds validated tc netem parameter tokens."""
    if delay_ms < 0 or jitter_ms < 0:
        raise ValueError("delay_ms and jitter_ms must be non-negative")
    if jitter_ms > 0 and delay_ms <= 0:
        raise ValueError("jitter_ms requires delay_ms > 0")
    if not (0.0 <= loss_pct <= 100.0):
        raise ValueError("loss_pct must be between 0 and 100")
    params: list[str] = []
    if delay_ms > 0:
        params.extend(["delay", f"{delay_ms:g}ms"])
        if jitter_ms > 0:
            params.append(f"{jitter_ms:g}ms")
    if loss_pct > 0:
        params.extend(["loss", f"{loss_pct:g}%"])
    if not params:
        raise ValueError("At least one of delay_ms or loss_pct must be non-zero")
    return params


def build_apply_cmd(delay_ms: float = 0.0, jitter_ms: float = 0.0, loss_pct: float = 0.0, dev: str = DEFAULT_DEV) -> list[str]:
    return ["tc", "qdisc", "replace", "dev", dev, "root", "netem", *build_netem_params(delay_ms, jitter_ms, loss_pct)]


def build_slow_guest_cmds(
    *,
    addr: str | None = None,
    port: int | None = None,
    delay_ms: float = 0.0,
    jitter_ms: float = 0.0,
    loss_pct: float = 0.0,
    dev: str = DEFAULT_DEV,
) -> list[list[str]]:
    """Builds tc prio + netem + u32 filter commands targeting one guest by loopback IP or TCP/UDP port."""
    if (addr is None) == (port is None):
        raise ValueError("Specify exactly one of addr or port")
    params = build_netem_params(delay_ms, jitter_ms, loss_pct)
    # Map all TOS values to band 1 (1:1 unshaped) so only u32-matched traffic enters band 3 (1:3 netem).
    cmds: list[list[str]] = [
        ["tc", "qdisc", "add", "dev", dev, "root", "handle", "1:", "prio", "bands", "3",
         "priomap", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0"],
        ["tc", "qdisc", "add", "dev", dev, "parent", "1:3", "handle", "30:", "netem", *params],
    ]
    if addr is not None:
        ip = ipaddress.IPv4Address(addr)
        if not ip.is_loopback:
            raise ValueError(f"Guest address must be loopback (127.0.0.0/8), got {addr}")
        cidr = f"{ip}/32"
        cmds.append(["tc", "filter", "add", "dev", dev, "protocol", "ip", "parent", "1:0", "prio", "1",
                     "u32", "match", "ip", "dst", cidr, "flowid", "1:3"])
        cmds.append(["tc", "filter", "add", "dev", dev, "protocol", "ip", "parent", "1:0", "prio", "2",
                     "u32", "match", "ip", "src", cidr, "flowid", "1:3"])
    else:
        if not isinstance(port, int) or not (1 <= port <= 65535):
            raise ValueError(f"Invalid port: {port}")
        p = str(port)
        cmds.append(["tc", "filter", "add", "dev", dev, "protocol", "ip", "parent", "1:0", "prio", "1",
                     "u32", "match", "ip", "dport", p, "0xffff", "flowid", "1:3"])
        cmds.append(["tc", "filter", "add", "dev", dev, "protocol", "ip", "parent", "1:0", "prio", "2",
                     "u32", "match", "ip", "sport", p, "0xffff", "flowid", "1:3"])
    return cmds


def _run_tc(cmd: list[str], allow_missing: bool = False) -> str:
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        err = (proc.stderr or proc.stdout).strip()
        if allow_missing and ("No such file or directory" in err or "Cannot delete qdisc with handle of zero" in err):
            return ""
        raise NetError(f"Command {' '.join(cmd)} failed ({proc.returncode}): {err}")
    return proc.stdout


def reset(dev: str = DEFAULT_DEV) -> None:
    """Removes any tc qdisc on dev, restoring clean loopback."""
    _run_tc(["tc", "qdisc", "del", "dev", dev, "root"], allow_missing=True)


def show(dev: str = DEFAULT_DEV) -> list[TcQdisc]:
    return parse_tc_qdisc(_run_tc(["tc", "qdisc", "show", "dev", dev]))


def apply(delay_ms: float = 0.0, jitter_ms: float = 0.0, loss_pct: float = 0.0, dev: str = DEFAULT_DEV) -> None:
    """Applies tc netem delay/jitter/loss to all packets on dev (per packet, so RTT ~= 2*delay_ms)."""
    reset(dev)
    _run_tc(build_apply_cmd(delay_ms=delay_ms, jitter_ms=jitter_ms, loss_pct=loss_pct, dev=dev))


def slow_guest(
    *,
    addr: str | None = None,
    port: int | None = None,
    delay_ms: float = 0.0,
    jitter_ms: float = 0.0,
    loss_pct: float = 0.0,
    dev: str = DEFAULT_DEV,
) -> None:
    """Shapes only traffic for one guest loopback IP or port, leaving all other traffic unshaped."""
    reset(dev)
    for cmd in build_slow_guest_cmds(addr=addr, port=port, delay_ms=delay_ms, jitter_ms=jitter_ms, loss_pct=loss_pct, dev=dev):
        _run_tc(cmd)


def cut(seconds: float, dev: str = DEFAULT_DEV) -> None:
    """Drops 100% of packets on dev for the given duration, then resets."""
    if seconds <= 0:
        raise ValueError("cut duration must be > 0")
    apply(loss_pct=100.0, dev=dev)
    ev = threading.Event()
    try:
        ev.wait(seconds)
    finally:
        reset(dev)


def measure_tcp(host: str = "127.0.0.1", count: int = 10, timeout: float = 2.0, port: int = 0) -> dict:
    """Measures TCP round-trip time over loopback using a short local echo exchange."""
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(1)
    actual_port = srv.getsockname()[1]
    srv.settimeout(timeout)

    def echo_server():
        try:
            conn, _ = srv.accept()
        except OSError:
            return
        with conn:
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            conn.settimeout(timeout)
            while True:
                try:
                    data = conn.recv(64)
                except OSError:
                    break
                if not data:
                    break
                try:
                    conn.sendall(data)
                except OSError:
                    break

    th = threading.Thread(target=echo_server, daemon=True)
    th.start()
    rtts_ms: list[float] = []
    failed = 0
    try:
        cli = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        cli.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        cli.settimeout(timeout)
        try:
            cli.connect((host, actual_port))
            for i in range(count):
                payload = f"p{i:04d}".encode("ascii")
                t0 = time.monotonic()
                cli.sendall(payload)
                got = cli.recv(64)
                t1 = time.monotonic()
                if got != payload:
                    failed += 1
                else:
                    rtts_ms.append((t1 - t0) * 1000.0)
        except OSError:
            failed = count - len(rtts_ms)
        finally:
            cli.close()
    finally:
        srv.close()
        th.join(timeout=1.0)

    return {
        "host": host,
        "port": actual_port,
        "sent": count,
        "ok": len(rtts_ms),
        "failed": failed,
        "min_ms": round(min(rtts_ms), 2) if rtts_ms else None,
        "median_ms": round(statistics.median(rtts_ms), 2) if rtts_ms else None,
        "max_ms": round(max(rtts_ms), 2) if rtts_ms else None,
    }


def measure_udp(host: str = "127.0.0.1", count: int = 100, timeout: float = 0.5, port: int = 0) -> dict:
    """Measures UDP round-trip time and round-trip packet loss over loopback."""
    srv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    srv.bind((host, port))
    actual_port = srv.getsockname()[1]
    srv.settimeout(0.05)
    stop = threading.Event()

    def echo_udp():
        while not stop.is_set():
            try:
                data, peer = srv.recvfrom(64)
            except socket.timeout:
                continue
            except OSError:
                break
            try:
                srv.sendto(data, peer)
            except OSError:
                break

    th = threading.Thread(target=echo_udp, daemon=True)
    th.start()
    rtts_ms: list[float] = []
    lost = 0
    cli = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    cli.settimeout(timeout)
    try:
        for i in range(count):
            payload = f"u{i:05d}".encode("ascii")
            t0 = time.monotonic()
            cli.sendto(payload, (host, actual_port))
            try:
                got, _ = cli.recvfrom(64)
                t1 = time.monotonic()
                if got == payload:
                    rtts_ms.append((t1 - t0) * 1000.0)
                else:
                    lost += 1
            except socket.timeout:
                lost += 1
    finally:
        cli.close()
        stop.set()
        srv.close()
        th.join(timeout=1.0)

    return {
        "host": host,
        "port": actual_port,
        "sent": count,
        "received": len(rtts_ms),
        "lost": lost,
        "loss_pct": round(100.0 * lost / count, 2) if count else 0.0,
        "min_ms": round(min(rtts_ms), 2) if rtts_ms else None,
        "median_ms": round(statistics.median(rtts_ms), 2) if rtts_ms else None,
        "max_ms": round(max(rtts_ms), 2) if rtts_ms else None,
    }


def measure_ping(host: str = "127.0.0.1", count: int = 10, interval: float = 0.05) -> PingStats:
    """Measures loopback RTT and loss via ping inside the namespace."""
    proc = subprocess.run(
        ["ping", "-n", "-c", str(count), "-i", str(interval), "-W", "1", host],
        capture_output=True,
        text=True,
    )
    return parse_ping_output(proc.stdout + "\n" + proc.stderr)


def verify_effect(
    *,
    delay_ms: float = 0.0,
    loss_pct: float = 0.0,
    host: str = "127.0.0.1",
    tcp_count: int = 6,
    udp_count: int = 80,
) -> dict:
    """Measures loopback traffic to prove tc netem delay and/or loss actually took effect."""
    result: dict = {"host": host}
    if delay_ms > 0:
        tcp = measure_tcp(host=host, count=tcp_count, timeout=max(2.0, delay_ms * 0.02))
        result["tcp"] = tcp
        # Loopback traverses lo once per direction, so expected RTT is ~2 * delay_ms.
        expected_min_rtt = delay_ms * 1.4
        if tcp["median_ms"] is None or tcp["median_ms"] < expected_min_rtt:
            raise NetError(
                f"netem delay check failed on {host}: median RTT {tcp['median_ms']} ms < expected >= {expected_min_rtt:.1f} ms"
            )
    if loss_pct > 0:
        udp_timeout = max(0.2, (delay_ms * 4.0) / 1000.0 + 0.1)
        udp = measure_udp(host=host, count=udp_count, timeout=udp_timeout)
        result["udp"] = udp
        if udp["lost"] == 0:
            raise NetError(f"netem loss check failed on {host}: 0/{udp_count} packets lost at {loss_pct}% configured loss")
    return result


def verify_self(dev: str = DEFAULT_DEV) -> dict:
    """Runs live measurements of baseline, delay+loss, cut, single-guest IP, single-guest port, and reset."""
    results = {}
    reset(dev)
    results["baseline_tcp"] = measure_tcp("127.0.0.1", count=10)

    apply(delay_ms=50, loss_pct=0, dev=dev)
    results["delay_50ms_tcp"] = measure_tcp("127.0.0.1", count=6)

    apply(delay_ms=10, loss_pct=20, dev=dev)
    results["delay_10ms_loss_20pct_udp"] = measure_udp("127.0.0.1", count=100, timeout=0.15)

    # Cut test: start cut in background thread and prove TCP connect times out during the cut and succeeds after.
    cut_started = threading.Event()
    cut_done = threading.Event()

    def do_cut():
        apply(loss_pct=100.0, dev=dev)
        cut_started.set()
        threading.Event().wait(0.8)
        reset(dev)
        cut_done.set()

    t_cut = threading.Thread(target=do_cut, daemon=True)
    t_cut.start()
    cut_started.wait(2.0)
    during_cut = measure_tcp("127.0.0.1", count=2, timeout=0.4)
    cut_done.wait(3.0)
    after_cut = measure_tcp("127.0.0.1", count=4, timeout=1.0)
    results["cut"] = {"during_ok": during_cut["ok"], "after_ok": after_cut["ok"], "after_median_ms": after_cut["median_ms"]}

    slow_guest(addr="127.0.0.2", delay_ms=40, dev=dev)
    results["slow_guest_ip"] = {
        "shaped_127_0_0_2": measure_tcp("127.0.0.2", count=5),
        "other_127_0_0_3": measure_tcp("127.0.0.3", count=5),
    }

    slow_guest(port=41234, delay_ms=40, dev=dev)
    results["slow_guest_port"] = {
        "shaped_41234": measure_tcp("127.0.0.1", count=5, port=41234),
        "other_41235": measure_tcp("127.0.0.1", count=5, port=41235),
    }

    reset(dev)
    results["after_reset_tcp"] = measure_tcp("127.0.0.1", count=10)
    return results


if __name__ == "__main__":
    import json
    if len(sys.argv) > 1 and sys.argv[1] == "verify":
        print(json.dumps(verify_self(), indent=2))
    else:
        print("usage: net.py verify (inside unshare -rn with lo up)", file=sys.stderr)
        raise SystemExit(2)
