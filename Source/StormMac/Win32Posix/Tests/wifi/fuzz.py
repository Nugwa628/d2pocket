#!/usr/bin/env python3
"""Unified runner for all Wi-Fi fuzz targets (*Fuzz.cpp, cmake/wifi/): fixed corpus or timed, sorted findings, strict 40m handshake rule."""

import argparse
from dataclasses import dataclass
import hashlib
import json
import os
import pathlib
import re
import shlex
import shutil
import signal
import subprocess
import sys
import time

import bench

MIN_HANDSHAKE_SECONDS = 40 * 60


@dataclass(frozen=True)
class FuzzTarget:
    name: str
    package: str
    source: pathlib.Path
    cmake_file: pathlib.Path | None
    default_args: tuple[str, ...]
    is_handshake: bool


def _repo_root_default() -> pathlib.Path:
    return pathlib.Path(__file__).resolve().parents[5]


def discover_targets(repo_root: pathlib.Path) -> list[FuzzTarget]:
    """Discovers all fuzz targets declared in cmake/wifi/*.cmake (including multiline ARGS) and standalone *Fuzz.cpp files."""
    tests_dir = repo_root / "Source/StormMac/Win32Posix/Tests"
    cmake_dir = repo_root / "cmake/wifi"
    found: dict[str, FuzzTarget] = {}

    if cmake_dir.is_dir():
        for cf in sorted(cmake_dir.glob("*.cmake")):
            text = cf.read_text(encoding="utf-8", errors="replace")
            pkg = cf.stem.upper()
            for m in re.finditer(r"(?:add_executable|_gate_program)\s*\(\s*([A-Za-z0-9_]+)\b([^)]*)\)", text, re.S):
                tname, body = m.group(1), m.group(2)
                fm = re.search(r"([A-Za-z0-9_]+Fuzz\.cpp)", body)
                if not fm:
                    continue
                src = tests_dir / fm.group(1)
                dargs: tuple[str, ...] = ()
                tm = re.search(rf"d2_add_test\s*\(\s*{re.escape(tname)}\b([^)]*)\)", text, re.S)
                if tm:
                    am = re.search(r"\bARGS\s+(.+?)(?:\s+(?:ENV|DATA|SKIP_REGULAR_EXPRESSION)\b|$)", tm.group(1), re.S)
                    if am:
                        dargs = tuple(shlex.split(am.group(1)))
                is_hs = ("WifiTls.cpp" in body) or ("GateFuzz" in fm.group(1)) or ("TlsFuzz" in fm.group(1))
                found[tname] = FuzzTarget(name=tname, package=pkg, source=src, cmake_file=cf, default_args=dargs, is_handshake=is_hs)

    known_sources = {t.source.name for t in found.values()}
    if tests_dir.is_dir():
        for cpp in sorted(tests_dir.glob("*Fuzz.cpp")):
            if cpp.name in known_sources:
                continue
            stem = re.sub(r"(?<!^)([A-Z])", r"_\1", cpp.stem).lower()
            tname = f"d2_{stem}"
            is_hs = "GateFuzz" in cpp.name or "TlsFuzz" in cpp.name
            found[tname] = FuzzTarget(name=tname, package="unlisted", source=cpp, cmake_file=None, default_args=(), is_handshake=is_hs)

    return [found[k] for k in sorted(found)]


def _sha256_file(path: pathlib.Path) -> str | None:
    if not path.is_file():
        return None
    h = hashlib.sha256()
    with path.open("rb") as fp:
        for chunk in iter(lambda: fp.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def compute_handshake_checksums(repo_root: pathlib.Path, mbedtls_dir: pathlib.Path | None, *, require_mbedtls: bool = True) -> dict:
    """Computes SHA-256 of WifiTls.cpp, WifiTls.h, WifiGateFuzz.cpp, and Mbed TLS config + library sources."""
    if require_mbedtls and (mbedtls_dir is None or not mbedtls_dir.is_dir()):
        raise ValueError("Mbed TLS library directory is required (--mbedtls-dir or D2_MBEDTLS_DIR) for handshake checksums")

    tls_cpp_sha = _sha256_file(repo_root / "Source/StormMac/Win32Posix/WifiTls.cpp")
    tls_h_sha = _sha256_file(repo_root / "Source/StormMac/Win32Posix/WifiTls.h")
    gate_fuzz_sha = _sha256_file(repo_root / "Source/StormMac/Win32Posix/Tests/WifiGateFuzz.cpp")

    cfg_h = hashlib.sha256()
    mbed_cmake_dir = repo_root / "cmake/mbedtls"
    manifest_file = None
    if mbed_cmake_dir.is_dir():
        for p in sorted(mbed_cmake_dir.rglob("*")):
            if p.is_file():
                rel = p.relative_to(mbed_cmake_dir).as_posix()
                cfg_h.update(f"{rel}:{_sha256_file(p)}\n".encode("ascii"))
                if re.fullmatch(r"mbedtls-.*\.sha256", p.name):
                    manifest_file = p
    mbed_cfg_sha = cfg_h.hexdigest()

    src_h = hashlib.sha256()
    src_files_hashed = 0
    if mbedtls_dir and mbedtls_dir.is_dir():
        if manifest_file and manifest_file.is_file():
            for line in manifest_file.read_text(encoding="utf-8", errors="replace").splitlines():
                parts = line.strip().split()
                if len(parts) == 2:
                    fp = mbedtls_dir / parts[1]
                    if not fp.is_file():
                        raise ValueError(f"{mbedtls_dir} is not the Mbed TLS library: {parts[1]} is missing")
                    src_h.update(f"{parts[1]}:{_sha256_file(fp)}\n".encode("ascii"))
                    src_files_hashed += 1
        else:
            for p in sorted(mbedtls_dir.rglob("*.[ch]")):
                rel = p.relative_to(mbedtls_dir).as_posix()
                src_h.update(f"{rel}:{_sha256_file(p)}\n".encode("ascii"))
                src_files_hashed += 1
    if require_mbedtls and src_files_hashed == 0:
        raise ValueError(f"Mbed TLS library directory {mbedtls_dir} contained 0 hashable library files")
    mbed_src_sha = src_h.hexdigest() if src_files_hashed else None

    mbed_combined = hashlib.sha256(f"cfg={mbed_cfg_sha}\nsrc={mbed_src_sha or 'none'}\n".encode("ascii")).hexdigest()
    sources_combined = hashlib.sha256(
        f"cpp={tls_cpp_sha}\nh={tls_h_sha}\nfuzz={gate_fuzz_sha}\nmbed={mbed_combined}\n".encode("ascii")
    ).hexdigest()
    return {
        "wifi_tls_cpp_sha256": tls_cpp_sha,
        "wifi_tls_h_sha256": tls_h_sha,
        "wifi_gate_fuzz_cpp_sha256": gate_fuzz_sha,
        "mbedtls_config_sha256": mbed_cfg_sha,
        "mbedtls_sources_sha256": mbed_src_sha,
        "mbedtls_files_hashed": src_files_hashed,
        "mbedtls_combined_sha256": mbed_combined,
        "sources_sha256": sources_combined,
    }


def _history_path(state_dir: pathlib.Path) -> pathlib.Path:
    return state_dir / "handshake_runs.json"


def _builds_path(state_dir: pathlib.Path) -> pathlib.Path:
    return state_dir / "handshake_builds.json"


def load_handshake_history(state_dir: pathlib.Path) -> list[dict]:
    p = _history_path(state_dir)
    return json.loads(p.read_text(encoding="utf-8")) if p.is_file() else []


def load_handshake_builds(state_dir: pathlib.Path) -> dict[str, dict]:
    p = _builds_path(state_dir)
    return json.loads(p.read_text(encoding="utf-8")) if p.is_file() else {}


def _save_json(path: pathlib.Path, obj) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(obj, indent=2), encoding="utf-8")
    tmp.replace(path)


def record_handshake_build(
    repo_root: pathlib.Path,
    mbedtls_dir: pathlib.Path | None,
    state_dir: pathlib.Path,
    lane_folder: pathlib.Path,
    *,
    target_name: str = "d2_wifi_gate_fuzz",
    binary: pathlib.Path | None = None,
) -> dict:
    """Verifies binary under lane_folder/src/build/ against lane_folder/src and repo_root sources (no mtime heuristics)."""
    lane_src = (lane_folder / "src").resolve()
    lane_build = (lane_src / "build").resolve()
    if not lane_src.is_dir():
        raise ValueError(f"Lane source folder not found: {lane_src}")
    bin_path = (binary if binary is not None else (lane_build / "asan" / target_name)).resolve()
    if not bin_path.is_file():
        raise FileNotFoundError(f"Handshake fuzzer binary not found under lane build: {bin_path}")
    try:
        bin_path.relative_to(lane_build)
    except ValueError as exc:
        raise ValueError(f"Binary {bin_path} is not inside lane build folder {lane_build}") from exc

    lane_sums = compute_handshake_checksums(lane_src, mbedtls_dir, require_mbedtls=True)
    repo_sums = compute_handshake_checksums(repo_root, mbedtls_dir, require_mbedtls=True)
    if lane_sums["sources_sha256"] != repo_sums["sources_sha256"]:
        raise ValueError("Lane src hashes do not match current repo tree; rebuild the lane before recording")

    # bin/build writes changed sources before it builds: after a failed build, or one of another target, the old program is still there.
    win32 = lane_src / "Source/StormMac/Win32Posix"
    deps = [win32 / "WifiTls.cpp", win32 / "WifiTls.h", win32 / "Tests/WifiGateFuzz.cpp", *(lane_src / "cmake/mbedtls").rglob("*"), *mbedtls_dir.rglob("*.[ch]")]
    if bin_path.stat().st_mtime_ns < max(p.stat().st_mtime_ns for p in deps if p.is_file()):
        raise ValueError(f"{bin_path} is older than its sources; build the asan target in this lane again")

    b_sha = _sha256_file(bin_path)
    assert b_sha is not None
    entry = {
        "timestamp": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "lane": str(lane_folder.resolve()),
        "binary": str(bin_path),
        "binary_sha256": b_sha,
        "proven": True,
        **lane_sums,
    }
    builds = load_handshake_builds(state_dir)
    builds[b_sha] = entry
    _save_json(_builds_path(state_dir), builds)
    return entry


def check_binary_provenance(binary: pathlib.Path, sums: dict, state_dir: pathlib.Path) -> tuple[bool, str, str]:
    """Only accepts binaries explicitly recorded via --record-build LANE_FOLDER for these exact sources."""
    b_sha = _sha256_file(binary) or ""
    builds = load_handshake_builds(state_dir)
    rec = builds.get(b_sha)
    if rec is None or not rec.get("proven", False):
        return False, "binary was not recorded via --record-build LANE_FOLDER; cannot prove built from these sources", b_sha
    if rec.get("sources_sha256") != sums["sources_sha256"]:
        return False, "recorded build sources do not match current tree", b_sha
    return True, "binary matches --record-build provenance for these sources", b_sha


def record_handshake_run(
    state_dir: pathlib.Path,
    *,
    target: str,
    mode: str,
    duration_s: float,
    runs: int,
    ok: bool,
    findings_count: int,
    before_sums: dict,
    after_sums: dict,
    binary_sha_before: str,
    binary_sha_after: str,
    provenance_ok: bool,
    provenance_reason: str,
) -> dict:
    changed_during_run = (
        before_sums["sources_sha256"] != after_sums["sources_sha256"]
        or binary_sha_before != binary_sha_after
    )
    qualifies = bool(
        mode == "timed"
        and ok
        and findings_count == 0
        and runs > 0
        and duration_s >= MIN_HANDSHAKE_SECONDS
        and provenance_ok
        and not changed_during_run
    )
    entry = {
        "timestamp": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "target": target,
        "mode": mode,
        "duration_s": round(duration_s, 2),
        "runs": runs,
        "ok": ok,
        "findings_count": findings_count,
        "binary_sha256": binary_sha_before,
        "provenance_ok": provenance_ok,
        "provenance_reason": provenance_reason,
        "changed_during_run": changed_during_run,
        "qualifies_40m": qualifies,
        **before_sums,
    }
    hist = load_handshake_history(state_dir)
    hist.append(entry)
    _save_json(_history_path(state_dir), hist)
    return entry


def check_handshake_status(repo_root: pathlib.Path, mbedtls_dir: pathlib.Path | None, state_dir: pathlib.Path) -> dict:
    """Says 'run again' unless a valid >=40m timed run proves these exact sources and no finding ever occurred on them."""
    now_sums = compute_handshake_checksums(repo_root, mbedtls_dir, require_mbedtls=True)
    hist = load_handshake_history(state_dir)
    cur_sha = now_sums["sources_sha256"]

    matching = [e for e in hist if e.get("sources_sha256") == cur_sha]
    # Any finding on the same sources cancels approval permanently until sources change.
    with_findings = [e for e in matching if e.get("findings_count", 0) > 0]
    if with_findings:
        return {
            "verdict": "run again",
            "reason": f"a finding was recorded on these sources at {with_findings[-1]['timestamp']}; sources must change before re-approval",
            "current": now_sums,
            "last_qualifying": None,
        }

    qualifying_idx = [
        i for i, e in enumerate(matching)
        if e.get("qualifies_40m")
        and e.get("mode") == "timed"
        and e.get("ok")
        and e.get("findings_count", 0) == 0
        and int(e.get("runs", 0)) > 0
        and float(e.get("duration_s", 0)) >= MIN_HANDSHAKE_SECONDS
        and e.get("provenance_ok")
        and not e.get("changed_during_run")
    ]
    if qualifying_idx:
        last_i = qualifying_idx[-1]
        last = matching[last_i]
        later_failed = [e for e in matching[last_i + 1:] if not e.get("ok")]
        if later_failed:
            return {
                "verdict": "run again",
                "reason": f"a later handshake run on the same sources failed at {later_failed[-1]['timestamp']}",
                "current": now_sums,
                "last_qualifying": last,
            }
        return {
            "verdict": "up to date",
            "reason": f"clean {last['duration_s']}s timed run ({last['runs']} runs) at {last['timestamp']} matches current sources",
            "current": now_sums,
            "last_qualifying": last,
        }

    any_qual = [e for e in hist if e.get("qualifies_40m")]
    if any_qual:
        prev = any_qual[-1]
        diffs = []
        if now_sums["wifi_tls_cpp_sha256"] != prev.get("wifi_tls_cpp_sha256"):
            diffs.append("WifiTls.cpp changed")
        if now_sums["wifi_tls_h_sha256"] != prev.get("wifi_tls_h_sha256"):
            diffs.append("WifiTls.h changed")
        if now_sums["wifi_gate_fuzz_cpp_sha256"] != prev.get("wifi_gate_fuzz_cpp_sha256"):
            diffs.append("WifiGateFuzz.cpp changed")
        if now_sums["mbedtls_combined_sha256"] != prev.get("mbedtls_combined_sha256"):
            diffs.append("Mbed TLS library/config changed")
        return {
            "verdict": "run again",
            "reason": ("; ".join(diffs) or "sources changed") + " since last 40-minute handshake run",
            "current": now_sums,
            "last_qualifying": prev,
        }

    if matching:
        last_try = matching[-1]
        if last_try.get("changed_during_run"):
            why = "sources or binary changed during the handshake run"
        elif not last_try.get("provenance_ok"):
            why = last_try.get("provenance_reason") or "cannot prove binary was built from current sources"
        elif last_try.get("mode") != "timed":
            why = "only corpus run recorded; requires timed run of at least 40 minutes"
        elif int(last_try.get("runs", 0)) <= 0:
            why = "handshake run executed 0 inputs"
        else:
            why = "no clean qualifying timed handshake run of at least 40 minutes recorded"
    else:
        why = "no clean qualifying timed handshake run of at least 40 minutes recorded"
    return {"verdict": "run again", "reason": why, "current": now_sums, "last_qualifying": None}


def _classify_finding(artifact_name: str, log_text: str) -> tuple[str, str]:
    summary_line = ""
    for line in log_text.splitlines():
        if any(tok in line for tok in ("ERROR: ", "SUMMARY: ", "runtime error:", "broken promise:", "Assertion")):
            summary_line = line.strip()[:240]
            break
    if "AddressSanitizer" in log_text:
        return "asan", summary_line or "AddressSanitizer finding"
    if "UndefinedBehaviorSanitizer" in log_text or "runtime error:" in log_text:
        return "ubsan", summary_line or "UndefinedBehaviorSanitizer finding"
    if "LeakSanitizer" in log_text or artifact_name.startswith("leak-"):
        return "leak", summary_line or "LeakSanitizer finding"
    if artifact_name.startswith("timeout-"):
        return "timeout", summary_line or "libFuzzer timeout"
    if artifact_name.startswith("oom-"):
        return "oom", summary_line or "libFuzzer out of memory"
    if "SIGABRT" in log_text or "abort" in log_text.lower():
        return "abort", summary_line or "abort"
    return "crash", summary_line or "fuzzer crash"


def _store_findings(target: FuzzTarget, raw_dir: pathlib.Path, findings_root: pathlib.Path, log_text: str, binary: pathlib.Path) -> list[dict]:
    kept = []
    if not raw_dir.is_dir():
        return kept
    for art in sorted(raw_dir.iterdir()):
        if not art.is_file():
            continue
        data = art.read_bytes()
        sha = hashlib.sha256(data).hexdigest()
        kind, summary = _classify_finding(art.name, log_text)
        dest = findings_root / target.name / kind / sha[:16]
        dest.mkdir(parents=True, exist_ok=True)
        in_path = dest / "input"
        if not in_path.exists():
            in_path.write_bytes(data)
        (dest / "log.txt").write_text(log_text, encoding="utf-8", errors="replace")
        meta = {
            "target": target.name,
            "package": target.package,
            "kind": kind,
            "sha256": sha,
            "size": len(data),
            "artifact_name": art.name,
            "timestamp": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
            "summary": summary,
            "kept_input": str(in_path),
            "repro_cmd": f"{binary} {in_path}",
        }
        (dest / "meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
        kept.append(meta)
        art.unlink(missing_ok=True)
    index_path = findings_root / "index.json"
    existing = json.loads(index_path.read_text(encoding="utf-8")) if index_path.is_file() else {}
    for m in kept:
        existing[f"{m['target']}:{m['kind']}:{m['sha256'][:16]}"] = m
    if existing or kept:
        findings_root.mkdir(parents=True, exist_ok=True)
        index_path.write_text(json.dumps(existing, indent=2, sort_keys=True), encoding="utf-8")
    return kept


def run_target(
    target: FuzzTarget,
    binary: pathlib.Path,
    *,
    work_dir: pathlib.Path,
    mode: str = "corpus",
    seconds: int = 10,
    runs: int | None = None,
    core: int | None = None,
    corpus_root: pathlib.Path | None = None,
    min_mem_gib: int = bench.MIN_MEM_GIB,
    timeout_pad: int = 60,
) -> dict:
    """Runs one fuzzer binary in its own session with 4 GB + wall-clock limits, killing its whole process group on timeout."""
    if min_mem_gib > 0:
        bench.check_memory(min_mem_gib)
    corpus_dir = (corpus_root / target.name) if corpus_root else (work_dir / "corpus" / target.name)
    corpus_dir.mkdir(parents=True, exist_ok=True)
    raw_dir = work_dir / "findings" / target.name / "_raw"
    shutil.rmtree(raw_dir, ignore_errors=True)
    raw_dir.mkdir(parents=True, exist_ok=True)
    logs_dir = work_dir / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    base_args = [a for a in target.default_args if not (mode == "timed" and a.startswith("-runs="))]
    if not any(a.startswith("-max_len=") for a in base_args):
        base_args.append("-max_len=4096")
    if mode == "timed":
        mode_args = [f"-max_total_time={seconds}", "-timeout=30", "-rss_limit_mb=2048", "-print_final_stats=1"]
        wall_timeout = max(30, seconds + timeout_pad)
    else:
        has_files = any(p.is_file() for p in corpus_dir.iterdir())
        if runs is not None:
            mode_args = [f"-runs={runs}", "-seed=1"]
        elif has_files:
            mode_args = ["-runs=0"]
        else:
            mode_args = [a for a in target.default_args if a.startswith("-runs=")] or ["-runs=1000", "-seed=1"]
        mode_args.extend(["-timeout=30", "-rss_limit_mb=2048", "-print_final_stats=1"])
        wall_timeout = max(60, timeout_pad * 5)

    cmd: list[str] = []
    if core is not None and shutil.which("taskset"):
        cmd.extend(["taskset", "-c", str(core)])
    if shutil.which("nice"):
        cmd.extend(["nice", "-n", "5"])
    cmd.extend([str(binary), *base_args, *mode_args, f"-artifact_prefix={raw_dir}/", str(corpus_dir)])

    env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY")}
    env.setdefault("UBSAN_OPTIONS", "halt_on_error=1")
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0:abort_on_error=1")
    env = bench.limited_env(env)

    t0 = time.monotonic()
    timed_out = False
    proc = subprocess.Popen(
        cmd,
        env=env,
        preexec_fn=bench.limit_preexec(binary),
        start_new_session=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    try:
        out_s, err_s = proc.communicate(timeout=wall_timeout)
        rc = proc.returncode
        combined_log = (out_s or "") + "\n" + (err_s or "")
    except subprocess.TimeoutExpired:
        timed_out = True
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        out_s, err_s = proc.communicate()
        rc = -signal.SIGKILL
        combined_log = (out_s or "") + "\n" + (err_s or "") + f"\nERROR: wall-clock limit {wall_timeout}s exceeded\n"
    elapsed = time.monotonic() - t0
    log_path = logs_dir / f"{target.name}.log"
    log_path.write_text(combined_log, encoding="utf-8", errors="replace")

    runs_match = re.search(r"stat::number_of_executed_units:\s*(\d+)", combined_log)
    exec_runs = int(runs_match.group(1)) if runs_match else 0

    kept = _store_findings(target, raw_dir, work_dir / "findings", combined_log, binary)
    shutil.rmtree(raw_dir, ignore_errors=True)

    extra_error = None
    if timed_out:
        extra_error = f"wall-clock limit {wall_timeout}s exceeded"
    elif rc != 0 and not kept:
        kind, summary = _classify_finding("crash", combined_log)
        dest = work_dir / "findings" / target.name / kind / f"exit-{rc}"
        dest.mkdir(parents=True, exist_ok=True)
        (dest / "log.txt").write_text(combined_log, encoding="utf-8", errors="replace")
        meta = {"target": target.name, "package": target.package, "kind": kind, "sha256": None, "size": 0, "summary": summary, "kept_input": None, "returncode": rc}
        (dest / "meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
        kept.append(meta)
    elif mode == "timed":
        min_expected = max(0.5, seconds - 2.0) if seconds >= 10 else seconds * 0.85
        if elapsed < min_expected:
            extra_error = f"ended early: ran {elapsed:.2f}s of {seconds}s requested"
        elif exec_runs <= 0:
            extra_error = "timed run executed 0 inputs"

    ok = rc == 0 and not kept and extra_error is None
    return {
        "target": target.name,
        "package": target.package,
        "mode": mode,
        "status": "passed" if ok else "failed",
        "ok": ok,
        "returncode": rc,
        "duration_s": round(elapsed, 2),
        "runs": exec_runs,
        "corpus_files": sum(1 for p in corpus_dir.iterdir() if p.is_file()),
        "findings": kept,
        "error": extra_error,
        "log": str(log_path),
    }


def _find_binary(target_name: str, build_dirs: list[pathlib.Path]) -> pathlib.Path | None:
    for d in build_dirs:
        cand = d / target_name
        if cand.is_file() and os.access(cand, os.X_OK):
            return cand
    return None


def _main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Run all Wi-Fi fuzz targets (*Fuzz.cpp / cmake/wifi/).")
    parser.add_argument("--repo", default=str(_repo_root_default()), help="Repository root")
    parser.add_argument("--build-dir", action="append", help="ASan build directory holding compiled fuzz targets (repeatable, or D2BENCH_ASAN_DIR)")
    parser.add_argument("--work", required=False, help="Working directory for corpus, findings, logs, and handshake state")
    parser.add_argument("--corpus", help="Optional root folder containing fixed corpora (<corpus>/<target>/)")
    parser.add_argument("--mbedtls-dir", default=os.environ.get("D2_MBEDTLS_DIR", ""), help="Mbed TLS source directory (or D2_MBEDTLS_DIR; required for handshake)")
    parser.add_argument("--mode", choices=("corpus", "timed"), default="corpus", help="Run fixed set/corpus or timed fuzzing")
    parser.add_argument("--seconds", type=int, default=10, help="Seconds per target in timed mode")
    parser.add_argument("--runs", type=int, help="Override -runs=N in corpus mode")
    parser.add_argument("--core", type=int, help="Pin each fuzzer to one CPU core via taskset")
    parser.add_argument("--target", action="append", help="Run only named target(s)")
    parser.add_argument("--record-build", metavar="LANE_FOLDER", help="Verify lane/src against repo and record handshake binary provenance")
    parser.add_argument("--list", action="store_true", help="List discovered fuzz targets and exit")
    parser.add_argument("--check-handshake", action="store_true", help="Check handshake 40m checksum freshness and exit 0 (up to date) or 2 (run again/error)")
    args = parser.parse_args(argv)

    repo = pathlib.Path(args.repo).resolve()
    mbed = pathlib.Path(args.mbedtls_dir).resolve() if args.mbedtls_dir else None
    targets = discover_targets(repo)

    if args.list:
        out = [
            {
                "name": t.name,
                "package": t.package,
                "source": str(t.source),
                "source_exists": t.source.is_file(),
                "cmake": str(t.cmake_file) if t.cmake_file else None,
                "is_handshake": t.is_handshake,
                "default_args": list(t.default_args),
            }
            for t in targets
        ]
        print(json.dumps(out, indent=2))
        return 0

    if not args.work:
        parser.error("--work is required unless --list is used")
    work_dir = pathlib.Path(args.work).resolve()
    state_dir = work_dir / "state"

    if args.record_build:
        try:
            rec = record_handshake_build(repo, mbed, state_dir, pathlib.Path(args.record_build).resolve())
        except (ValueError, FileNotFoundError) as exc:
            print(json.dumps({"ok": False, "error": str(exc)}, indent=2), file=sys.stderr)
            return 2
        print(json.dumps(rec, indent=2))
        return 0

    if args.check_handshake:
        try:
            st = check_handshake_status(repo, mbed, state_dir)
        except ValueError as exc:
            print(json.dumps({"verdict": "error", "error": str(exc)}, indent=2), file=sys.stderr)
            return 2
        print(json.dumps(st, indent=2))
        return 0 if st["verdict"] == "up to date" else 2

    build_dirs = [pathlib.Path(d).resolve() for d in (args.build_dir or [])]
    if not build_dirs and os.environ.get("D2BENCH_ASAN_DIR"):
        build_dirs.append(pathlib.Path(os.environ["D2BENCH_ASAN_DIR"]).resolve())

    want_names = set(args.target) if args.target else None
    selected = [t for t in targets if want_names is None or t.name in want_names]
    if want_names:
        unknown = sorted(want_names - {t.name for t in selected})
        if unknown:
            print(f"Unknown fuzz target(s): {', '.join(unknown)}", file=sys.stderr)
            return 2

    # Handshake runs strictly require a valid Mbed TLS library directory to hash.
    if any(t.is_handshake and _find_binary(t.name, build_dirs) is not None for t in selected):
        try:
            compute_handshake_checksums(repo, mbed, require_mbedtls=True)
        except ValueError as exc:
            print(json.dumps({"ok": False, "error": str(exc)}, indent=2), file=sys.stderr)
            return 2

    results = []
    ran = 0
    failed = 0
    for t in selected:
        binary = _find_binary(t.name, build_dirs)
        if binary is None:
            results.append({
                "target": t.name,
                "package": t.package,
                "status": "skipped",
                "ok": None,
                "reason": f"skipped, needs {t.package} asan build (binary {t.name} not found)",
            })
            continue
        ran += 1
        before_sums = compute_handshake_checksums(repo, mbed, require_mbedtls=True) if t.is_handshake else None
        prov_ok, prov_reason, bsha_before = check_binary_provenance(binary, before_sums, state_dir) if t.is_handshake else (True, "", "")
        res = run_target(
            t,
            binary,
            work_dir=work_dir,
            mode=args.mode,
            seconds=args.seconds,
            runs=args.runs,
            core=args.core,
            corpus_root=pathlib.Path(args.corpus).resolve() if args.corpus else None,
        )
        if t.is_handshake:
            after_sums = compute_handshake_checksums(repo, mbed, require_mbedtls=True)
            bsha_after = _sha256_file(binary) or ""
            rec = record_handshake_run(
                state_dir,
                target=t.name,
                mode=args.mode,
                duration_s=res["duration_s"],
                runs=res["runs"],
                ok=res["ok"],
                findings_count=len(res["findings"]),
                before_sums=before_sums,
                after_sums=after_sums,
                binary_sha_before=bsha_before,
                binary_sha_after=bsha_after,
                provenance_ok=prov_ok,
                provenance_reason=prov_reason,
            )
            res["handshake_checksums"] = rec
        if not res["ok"]:
            failed += 1
        results.append(res)

    skipped = len(results) - ran
    if failed > 0:
        status, ok, exit_code = "failed", False, 1
    elif skipped > 0 or ran == 0:
        status, ok, exit_code = "skipped", False, bench.SKIP_EXIT_CODE
    else:
        status, ok, exit_code = "passed", True, 0

    try:
        hs_status = check_handshake_status(repo, mbed, state_dir)
    except ValueError as exc:
        hs_status = {"verdict": "run again", "reason": str(exc)}
    summary = {
        "ok": ok,
        "status": status,
        "ran": ran,
        "failed": failed,
        "skipped": skipped,
        "handshake_status": hs_status,
        "targets": results,
    }
    work_dir.mkdir(parents=True, exist_ok=True)
    (work_dir / "fuzz_result.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(json.dumps(summary, indent=2))
    return exit_code


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
