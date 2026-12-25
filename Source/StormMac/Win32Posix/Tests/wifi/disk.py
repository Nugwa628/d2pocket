#!/usr/bin/env python3
"""Small tmpfs filesystem inside an unshare -rmn mount namespace for full-disk tests."""

import errno
import os
import pathlib
import re
import subprocess
import sys

PAGE_SIZE = os.sysconf("SC_PAGE_SIZE")
FILLER_NAME = ".bench_disk_filler"
PROBE_NAME = ".bench_disk_probe"


class DiskError(RuntimeError):
    """Raised when mounting, verifying, or unmounting a small filesystem fails."""


def parse_size(spec: str | int) -> int:
    """Parses byte sizes such as 64K, 1M, or 16384 into a positive byte count."""
    if isinstance(spec, int):
        if spec <= 0:
            raise ValueError(f"Disk size must be positive, got {spec}")
        return spec
    m = re.fullmatch(r"\s*(\d+)\s*([KkMmGg])?[Bb]?\s*", str(spec))
    if not m:
        raise ValueError(f"Invalid disk size {spec!r} (expected e.g. 64K, 256K, 1M)")
    num = int(m.group(1))
    if num <= 0:
        raise ValueError(f"Disk size must be positive, got {spec!r}")
    mult = {"k": 1024, "m": 1024 ** 2, "g": 1024 ** 3}.get((m.group(2) or "").lower(), 1)
    return num * mult


def mount_points() -> list[str]:
    """Every mount of this process. The kernel writes a space in a path as \\040."""
    text = pathlib.Path("/proc/self/mountinfo").read_text(encoding="utf-8", errors="surrogateescape")
    return [re.sub(r"\\([0-7]{3})", lambda m: chr(int(m[1], 8)), ln.split(" ")[4]) for ln in text.splitlines()]


def is_mounted(path: str | os.PathLike) -> bool:
    """Is exactly this path a mount?"""
    return os.path.realpath(path) in mount_points()


class SmallDisk:
    """A bounded tmpfs mounted on path inside the current mount namespace."""

    def __init__(self, path: pathlib.Path, size_bytes: int):
        self.path = path
        self.size_bytes = size_bytes
        self._mounted = True

    def stats(self) -> dict:
        st = os.statvfs(self.path)
        total = st.f_blocks * st.f_frsize
        free = st.f_bfree * st.f_frsize
        avail = st.f_bavail * st.f_frsize
        return {
            "path": str(self.path),
            "total_bytes": total,
            "free_bytes": free,
            "avail_bytes": avail,
            "used_bytes": total - free,
        }

    def fill(self, leave_bytes: int = 0) -> pathlib.Path:
        """Consumes space in the mount until at most leave_bytes remain available."""
        if leave_bytes < 0:
            raise ValueError("leave_bytes must be >= 0")
        filler = self.path / FILLER_NAME
        filler.unlink(missing_ok=True)
        st = self.stats()
        want = max(0, st["avail_bytes"] - leave_bytes)
        chunk = b"\0" * PAGE_SIZE
        written = 0
        fd = os.open(filler, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        try:
            while written < want:
                step = min(len(chunk), want - written)
                try:
                    n = os.write(fd, chunk[:step])
                    if n <= 0:
                        break
                    written += n
                except OSError as exc:
                    if exc.errno == errno.ENOSPC:
                        break
                    raise
            if leave_bytes == 0:
                while True:
                    try:
                        if os.write(fd, b"\0" * 512) <= 0:
                            break
                    except OSError as exc:
                        if exc.errno == errno.ENOSPC:
                            break
                        raise
        finally:
            os.close(fd)
        return filler

    def free_space(self) -> None:
        (self.path / FILLER_NAME).unlink(missing_ok=True)

    def verify_full(self) -> dict:
        """Proves a 4 KiB write fails with ENOSPC; raises DiskError if the write succeeds."""
        probe = self.path / PROBE_NAME
        probe.unlink(missing_ok=True)
        fd = -1
        try:
            fd = os.open(probe, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
            os.write(fd, b"x" * PAGE_SIZE)
            raise DiskError(f"Expected ENOSPC on {self.path}, but writing {PAGE_SIZE} bytes succeeded")
        except OSError as exc:
            if exc.errno != errno.ENOSPC:
                raise DiskError(f"Expected ENOSPC on {self.path}, got {exc}") from exc
            return {"ok": True, "enospc": True, **self.stats()}
        finally:
            if fd >= 0:
                os.close(fd)
            probe.unlink(missing_ok=True)

    def unmount(self) -> None:
        if not self._mounted:
            return
        self._mounted = False
        if not is_mounted(self.path):
            return
        proc = subprocess.run(["umount", str(self.path)], capture_output=True, text=True)
        if proc.returncode != 0:
            proc2 = subprocess.run(["umount", "-l", str(self.path)], capture_output=True, text=True)
            if proc2.returncode != 0:
                raise DiskError(f"Failed to unmount {self.path}: {(proc2.stderr or proc.stderr).strip()}")

    def __enter__(self) -> "SmallDisk":
        return self

    def __exit__(self, *exc) -> None:
        self.unmount()


def mount_small_fs(path: str | os.PathLike, size_bytes: int | str) -> SmallDisk:
    """Mounts a small tmpfs of size_bytes on path (requires unshare -rmn or CAP_SYS_ADMIN)."""
    want = parse_size(size_bytes)
    rounded = max(PAGE_SIZE, ((want + PAGE_SIZE - 1) // PAGE_SIZE) * PAGE_SIZE)
    target = pathlib.Path(path).resolve()
    target.mkdir(parents=True, exist_ok=True)
    if is_mounted(target):
        raise DiskError(f"{target} is already a mount point")
    proc = subprocess.run(
        ["mount", "-t", "tmpfs", "-o", f"size={rounded},mode=0700", "tmpfs", str(target)],
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0:
        err = (proc.stderr or proc.stdout).strip()
        raise DiskError(f"mount tmpfs on {target} failed (run inside unshare -rmn): {err}")
    sd = SmallDisk(target, rounded)
    st = sd.stats()
    # Guard against a silent no-op mount falling back to the host filesystem.
    if st["total_bytes"] > rounded + PAGE_SIZE or not is_mounted(target):
        sd.unmount()
        raise DiskError(f"Mounted filesystem size mismatch on {target}: got {st['total_bytes']} bytes, expected {rounded}")
    return sd


if __name__ == "__main__":
    import json
    import tempfile

    if len(sys.argv) > 1 and sys.argv[1] == "verify":
        with tempfile.TemporaryDirectory() as tmp:
            mnt = pathlib.Path(tmp) / "small"
            with mount_small_fs(mnt, 64 * 1024) as d:
                d.fill(leave_bytes=0)
                out = d.verify_full()
                d.free_space()
        print(json.dumps(out, indent=2))
    else:
        print("usage: disk.py verify (inside unshare -rmn)", file=sys.stderr)
        raise SystemExit(2)
