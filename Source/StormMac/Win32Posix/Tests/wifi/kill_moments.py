#!/usr/bin/env python3
"""Kill-at-a-named-moment harness (D2_WIFI_KILL): count per-kind moments, sweep with SIGKILL, verify exact moment and files."""

import argparse
from dataclasses import dataclass
import json
import os
import pathlib
import signal
import subprocess
import sys

import bench

ENV_VAR = "D2_WIFI_KILL"
KINDS = ("write", "sync", "rename", "message")
WHENS_BY_KIND = {
    "write": ("before", "half", "after"),
    "sync": ("before", "after"),
    "rename": ("before", "after"),
    "message": ("before", "after"),
}


class KillMomentError(RuntimeError):
    """Raised when counting or sweeping kill moments fails."""


@dataclass(frozen=True)
class KillSpec:
    kind: str
    index: int
    when: str = "before"
    log_dir: str | None = None


@dataclass(frozen=True)
class Moment:
    seq: int
    kind: str
    kind_index: int
    detail: str


def format_spec(kind: str, index: int, when: str = "before", log_dir: str | os.PathLike | None = None) -> str:
    if kind not in KINDS:
        raise ValueError(f"Unknown kill moment kind {kind!r}; expected one of {KINDS}")
    if not isinstance(index, int) or index < 1:
        raise ValueError(f"Kill moment index must be >= 1, got {index!r}")
    allowed = WHENS_BY_KIND[kind]
    if when not in allowed:
        raise ValueError(f"Timing {when!r} is not allowed for {kind!r}; expected one of {allowed}")
    base = f"{kind}:{index}:{when}"
    return f"{base}:{pathlib.Path(log_dir).resolve()}" if log_dir else base


def parse_spec(spec: str) -> KillSpec:
    parts = spec.strip().split(":", 3)
    if len(parts) < 2:
        raise ValueError(f"Invalid {ENV_VAR} spec {spec!r}; expected <kind>:<n>[:<when>[:<log_dir>]]")
    kind = parts[0]
    if kind not in KINDS:
        raise ValueError(f"Invalid kind {kind!r} in {spec!r}; expected one of {KINDS}")
    try:
        index = int(parts[1])
    except ValueError as exc:
        raise ValueError(f"Invalid index in {spec!r}") from exc
    if index < 1:
        raise ValueError(f"Kill moment index must be >= 1 in {spec!r}")
    when = parts[2] if len(parts) >= 3 else "before"
    allowed = WHENS_BY_KIND[kind]
    if when not in allowed:
        raise ValueError(f"Timing {when!r} is not allowed for {kind!r}; expected one of {allowed}")
    log_dir = parts[3] if len(parts) == 4 and parts[3] else None
    return KillSpec(kind=kind, index=index, when=when, log_dir=log_dir)


def count_env(log_dir: str | os.PathLike) -> dict[str, str]:
    p = pathlib.Path(log_dir).resolve()
    p.mkdir(parents=True, exist_ok=True)
    return {ENV_VAR: f"count:{p}"}


def _parse_line(line: str, lineno: int, p: pathlib.Path) -> tuple[str, int, str]:
    parts = line.split(None, 2)
    if len(parts) < 2:
        raise KillMomentError(f"Malformed moments line {lineno} in {p}: {line!r}")
    kind = parts[0]
    if kind not in KINDS:
        raise KillMomentError(f"Unknown moment kind {kind!r} at line {lineno} in {p}")
    try:
        kidx = int(parts[1])
    except ValueError as exc:
        raise KillMomentError(f"Bad per-kind number at line {lineno} in {p}: {line!r}") from exc
    if kidx < 1:
        raise KillMomentError(f"Non-positive {kind} number {kidx} at line {lineno} in {p}")
    detail = parts[2] if len(parts) == 3 else ""
    return kind, kidx, detail


def parse_moments_log(path: str | os.PathLike) -> list[Moment]:
    """Parses a counting-mode log where each kind is numbered sequentially from 1."""
    p = pathlib.Path(path)
    try:
        raw = p.read_text(encoding="utf-8")
    except OSError as exc:
        raise KillMomentError(f"Unreadable moments log {p}: {exc}") from exc
    expected_per_kind: dict[str, int] = {}
    moments: list[Moment] = []
    for lineno, line in enumerate(raw.splitlines(), 1):
        text = line.strip()
        if not text:
            continue
        kind, kidx, detail = _parse_line(text, lineno, p)
        want = expected_per_kind.get(kind, 0) + 1
        if kidx != want:
            raise KillMomentError(f"Out-of-order {kind} number {kidx} (expected {want}) at line {lineno} in {p}")
        expected_per_kind[kind] = kidx
        moments.append(Moment(seq=len(moments) + 1, kind=kind, kind_index=kidx, detail=detail))
    return moments


def parse_kill_log(path: str | os.PathLike) -> Moment:
    """Parses a kill-mode log: must contain exactly ONE line '<kind> <n> <name>' (n >= 1, not required to be 1)."""
    p = pathlib.Path(path)
    try:
        raw = p.read_text(encoding="utf-8")
    except OSError as exc:
        raise KillMomentError(f"Unreadable kill log {p}: {exc}") from exc
    lines = [ln.strip() for ln in raw.splitlines() if ln.strip()]
    if len(lines) != 1:
        raise KillMomentError(f"Kill log {p} must contain exactly 1 line, got {len(lines)}")
    kind, kidx, detail = _parse_line(lines[0], 1, p)
    return Moment(seq=1, kind=kind, kind_index=kidx, detail=detail)


def read_process_logs(log_dir: pathlib.Path) -> list[Moment]:
    logs = sorted(log_dir.glob("kill-*.log"))
    out: list[Moment] = []
    for lp in logs:
        for m in parse_moments_log(lp):
            out.append(Moment(seq=len(out) + 1, kind=m.kind, kind_index=m.kind_index, detail=m.detail))
    return out


def read_kill_log(log_dir: pathlib.Path, pid: int | None = None) -> Moment | None:
    if pid is not None:
        lp = log_dir / f"kill-{pid}.log"
        return parse_kill_log(lp) if lp.is_file() else None
    logs = sorted(log_dir.glob("kill-*.log"))
    if not logs:
        return None
    if len(logs) != 1:
        raise KillMomentError(f"Expected 1 kill log in {log_dir}, found {len(logs)}")
    return parse_kill_log(logs[0])


def was_killed_by_sigkill(proc: subprocess.CompletedProcess | int) -> bool:
    rc = proc.returncode if isinstance(proc, subprocess.CompletedProcess) else proc
    return rc in (-signal.SIGKILL, 128 + signal.SIGKILL)


def run_limited(cmd: list[str], *, env: dict[str, str] | None = None, timeout: float = 30.0) -> subprocess.CompletedProcess:
    return bench.run_limited(cmd, env=env, timeout=timeout)


class MomentSweeper:
    """Runs once in count mode to list per-kind moments, then kills at each moment and verifies exact hit + files."""

    def __init__(self, work_dir: str | os.PathLike):
        self.work_dir = pathlib.Path(work_dir).resolve()
        self.work_dir.mkdir(parents=True, exist_ok=True)

    def count(self, runner) -> list[Moment]:
        log_dir = self.work_dir / "count_logs"
        if log_dir.exists():
            for p in log_dir.glob("kill-*.log"):
                p.unlink(missing_ok=True)
        log_dir.mkdir(parents=True, exist_ok=True)
        proc = runner(count_env(log_dir))
        if proc.returncode != 0:
            raise KillMomentError(f"Counting run failed with exit code {proc.returncode}: {(proc.stderr or proc.stdout).strip()}")
        moments = read_process_logs(log_dir)
        if not moments:
            raise KillMomentError("not proven: built without kill points (counting run recorded 0 moments)")
        return moments

    def sweep(
        self,
        runner,
        verify,
        *,
        moments: list[Moment] | None = None,
        kind: str = "all",
        when: str = "before",
        indices: list[int] | None = None,
    ) -> dict:
        if kind != "all" and kind not in KINDS:
            raise ValueError(f"Unknown kind {kind!r}; expected 'all' or one of {KINDS}")
        all_moments = self.count(runner) if moments is None else list(moments)
        selected = [m for m in all_moments if kind == "all" or m.kind == kind]
        if indices is not None:
            want = set(indices)
            selected = [m for m in selected if m.kind_index in want]
        if not selected:
            raise KillMomentError(f"No moments matched kind={kind!r} indices={indices!r}")

        results = []
        faults = []
        not_proven_reasons = []
        killed = 0
        for m in selected:
            if when not in WHENS_BY_KIND[m.kind]:
                raise ValueError(f"Timing {when!r} is not allowed for {m.kind!r}")
            step_log_dir = self.work_dir / f"step_{m.seq:04d}_{m.kind}_{m.kind_index}"
            if step_log_dir.exists():
                for p in step_log_dir.glob("kill-*.log"):
                    p.unlink(missing_ok=True)
            step_log_dir.mkdir(parents=True, exist_ok=True)
            spec = format_spec(m.kind, m.kind_index, when, log_dir=step_log_dir)
            try:
                proc = runner({ENV_VAR: spec})
            except subprocess.TimeoutExpired as exc:
                faults.append({"kind": "limit_exceeded", "spec": spec, "detail": f"timed out after {exc.timeout}s"})
                results.append({"seq": m.seq, "kind": m.kind, "kind_index": m.kind_index, "detail": m.detail, "spec": spec, "returncode": None, "killed": False, "struck": None, "verify_error": None})
                continue

            got_sigkill = was_killed_by_sigkill(proc)
            struck = None
            log_err = None
            try:
                struck = read_kill_log(step_log_dir)
            except KillMomentError as exc:
                log_err = str(exc)

            entry = {
                "seq": m.seq,
                "kind": m.kind,
                "kind_index": m.kind_index,
                "detail": m.detail,
                "spec": spec,
                "returncode": proc.returncode,
                "killed": got_sigkill,
                "struck": struck.__dict__ if struck else None,
                "verify_error": None,
            }
            if log_err:
                faults.append({"kind": "wrong_moment", "spec": spec, "detail": log_err})
            elif not got_sigkill and struck is None:
                not_proven_reasons.append(f"not proven: built without kill points ({m.kind}:{m.kind_index})")
            elif not got_sigkill:
                faults.append({"kind": "not_killed", "spec": spec, "detail": f"expected SIGKILL, got exit {proc.returncode}"})
            else:
                killed += 1
                if struck is None or (struck.kind, struck.kind_index, struck.detail) != (m.kind, m.kind_index, m.detail):
                    faults.append({
                        "kind": "wrong_moment",
                        "spec": spec,
                        "detail": f"expected ({m.kind}, {m.kind_index}, {m.detail!r}), struck {struck}",
                    })

            if verify is None:
                not_proven_reasons.append("not proven: no check program given to verify files left behind")
            else:
                err = verify(m, proc)
                if err:
                    entry["verify_error"] = str(err)
                    faults.append({"kind": "verify_failed", "spec": spec, "detail": str(err)})
            results.append(entry)

        if faults:
            status = "failed"
        elif not_proven_reasons:
            status = "not_proven"
        else:
            status = "passed"
        summary = {
            "ok": status == "passed",
            "status": status,
            "counted": len(all_moments),
            "swept": len(selected),
            "killed": killed,
            "kind": kind,
            "when": when,
            "results": results,
            "faults": faults,
            "not_proven": list(dict.fromkeys(not_proven_reasons)),
        }
        (self.work_dir / "kill_sweep.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
        return summary


def _main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Count and sweep D2_WIFI_KILL moments with 4 GB + time limits.")
    parser.add_argument("--work", required=True, help="Directory for logs and kill_sweep.json")
    parser.add_argument("--kind", choices=("all", *KINDS), default="all", help="Moment kind to sweep")
    parser.add_argument("--when", choices=("before", "half", "after"), default="before", help="Kill timing (half only for write)")
    parser.add_argument("--timeout", type=float, default=30.0, help="Per-run time limit in seconds")
    parser.add_argument("--check", help="Shell command or program to verify files left behind after each kill")
    parser.add_argument("--count-only", action="store_true", help="Only run once and print counted moments")
    parser.add_argument("cmd", nargs=argparse.REMAINDER, help="Command after --")
    args = parser.parse_args(argv)
    cmd = args.cmd[1:] if args.cmd and args.cmd[0] == "--" else args.cmd
    if not cmd:
        parser.error("Provide a command after --")
    if args.when == "half" and args.kind != "write":
        parser.error("--when half is only allowed with --kind write")

    work = pathlib.Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)

    def runner(extra_env: dict[str, str]):
        return run_limited(cmd, env=dict(os.environ, **extra_env), timeout=args.timeout)

    def verify_cmd(moment: Moment, _proc) -> str | None:
        env = dict(os.environ, D2_KILL_KIND=moment.kind, D2_KILL_INDEX=str(moment.kind_index), D2_KILL_NAME=moment.detail)
        try:
            cp = run_limited(["/bin/sh", "-c", args.check], env=env, timeout=args.timeout)
        except subprocess.TimeoutExpired:
            return f"check program timed out after {args.timeout}s"
        if cp.returncode != 0:
            return f"check failed (rc={cp.returncode}): {(cp.stderr or cp.stdout).strip()}"
        return None

    sweeper = MomentSweeper(work)
    try:
        moments = sweeper.count(runner)
        if args.count_only:
            print(json.dumps([m.__dict__ for m in moments], indent=2))
            return 0
        res = sweeper.sweep(
            runner,
            verify_cmd if args.check else None,
            moments=moments,
            kind=args.kind,
            when=args.when,
        )
    except (KillMomentError, subprocess.TimeoutExpired, ValueError) as exc:
        err = {"ok": False, "status": "failed", "faults": [{"kind": "limit_exceeded" if isinstance(exc, subprocess.TimeoutExpired) else "error", "detail": str(exc)}]}
        (work / "kill_sweep.json").write_text(json.dumps(err, indent=2), encoding="utf-8")
        print(json.dumps(err, indent=2), file=sys.stderr)
        return 1

    print(json.dumps(res, indent=2))
    if res["status"] == "passed":
        return 0
    if res["status"] == "not_proven":
        return bench.NOT_PROVEN_EXIT_CODE
    return 1


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
