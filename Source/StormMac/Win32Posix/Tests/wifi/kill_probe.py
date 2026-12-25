#!/usr/bin/env python3
"""Small reference program implementing the KILL.md D2_WIFI_KILL contract for testing kill_moments.py."""

import os
import pathlib
import signal
import sys
import threading

VALID_KINDS = ("write", "sync", "rename", "message")
VALID_WHENS = {
    "write": ("before", "half", "after"),
    "sync": ("before", "after"),
    "rename": ("before", "after"),
    "message": ("before", "after"),
}


class KillHook:
    def __init__(self, spec: str):
        self.lock = threading.Lock()
        self.count_mode = False
        self.log_path: pathlib.Path | None = None
        self.target_kind: str | None = None
        self.target_n = 0
        self.target_when = "before"
        self.by_kind: dict[str, int] = {}
        if not spec:
            return
        if spec.startswith("count:"):
            log_dir = pathlib.Path(spec.split(":", 1)[1])
            log_dir.mkdir(parents=True, exist_ok=True)
            self.count_mode = True
            self.log_path = log_dir / f"kill-{os.getpid()}.log"
            return
        parts = spec.split(":", 3)
        if len(parts) < 2 or parts[0] not in VALID_KINDS:
            print(f"D2_WIFI_KILL invalid value {spec!r}: expected <write|sync|rename|message>:<n>[:<when>[:<log_dir>]]", file=sys.stderr)
            raise SystemExit(2)
        self.target_kind = parts[0]
        try:
            self.target_n = int(parts[1])
        except ValueError:
            print(f"D2_WIFI_KILL invalid index in {spec!r}", file=sys.stderr)
            raise SystemExit(2)
        if self.target_n < 1:
            print(f"D2_WIFI_KILL index must be >= 1 in {spec!r}", file=sys.stderr)
            raise SystemExit(2)
        self.target_when = parts[2] if len(parts) >= 3 else "before"
        if self.target_when not in VALID_WHENS[self.target_kind]:
            print(f"D2_WIFI_KILL invalid timing {self.target_when!r} for {self.target_kind!r} (half is only allowed for write)", file=sys.stderr)
            raise SystemExit(2)
        if len(parts) == 4 and parts[3]:
            log_dir = pathlib.Path(parts[3])
            log_dir.mkdir(parents=True, exist_ok=True)
            self.log_path = log_dir / f"kill-{os.getpid()}.log"

    def _log(self, kind: str, n: int, name: str) -> None:
        if self.log_path is None:
            return
        fd = os.open(self.log_path, os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o600)
        try:
            os.write(fd, f"{kind} {n} {name}\n".encode("utf-8"))
            os.fsync(fd)
        finally:
            os.close(fd)

    def _die(self) -> None:
        os.kill(os.getpid(), signal.SIGKILL)

    def hit(self, kind: str, name: str, do_op, do_half=None):
        # One lock around counter, log line, and action as decided in KILL.md.
        with self.lock:
            n = self.by_kind.get(kind, 0) + 1
            self.by_kind[kind] = n
            if self.count_mode:
                self._log(kind, n, name)
                return do_op()
            matched = self.target_kind == kind and self.target_n == n
            if not matched:
                return do_op()
            # Kill mode writes exactly ONE line, immediately before SIGKILL.
            if self.target_when == "before":
                self._log(kind, n, name)
                self._die()
            if self.target_when == "half":
                if do_half is not None:
                    do_half()
                self._log(kind, n, name)
                self._die()
            res = do_op()
            self._log(kind, n, name)
            self._die()
            return res


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        print("usage: kill_probe.py atomic|inplace_bug|wrong_moment|no_kill_points|empty STATE_DIR", file=sys.stderr)
        return 2
    mode, state_dir = argv[1], pathlib.Path(argv[2])
    state_dir.mkdir(parents=True, exist_ok=True)
    target = state_dir / "save.dat"
    payload = b"NEW_VALID_V2_PAYLOAD\n"
    spec = "" if mode == "no_kill_points" else os.environ.get("D2_WIFI_KILL", "")
    hook = KillHook(spec)

    if mode == "empty":
        return 0

    if mode == "wrong_moment":
        hook.hit("write", "WRONG_FILE.tmp", lambda: None)
        return 0

    if mode == "inplace_bug":
        fd = os.open(target, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        try:
            hook.hit("write", "save.dat", lambda: os.write(fd, payload), lambda: os.write(fd, payload[:7]))
            hook.hit("sync", "save.dat", lambda: os.fsync(fd))
        finally:
            os.close(fd)
        return 0

    tmp = state_dir / "save.dat.tmp"
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    try:
        hook.hit("write", "save.dat.tmp", lambda: os.write(fd, payload), lambda: os.write(fd, payload[:7]))
        hook.hit("sync", "save.dat.tmp", lambda: os.fsync(fd))
    finally:
        os.close(fd)
    hook.hit("rename", "save.dat.tmp->save.dat", lambda: os.replace(tmp, target))
    dfd = os.open(state_dir, os.O_RDONLY)
    try:
        hook.hit("sync", "dir", lambda: os.fsync(dfd))
    finally:
        os.close(dfd)
    msg_file = state_dir / "sent.msg"
    hook.hit("message", "Written", lambda: msg_file.write_text("Written 2\n", encoding="ascii"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
