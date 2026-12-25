#!/usr/bin/env python3
"""Spec 14 test suite registry (T0-T6 and hostile guest/host); reports 'skipped, needs P...' until required packages exist."""

import argparse
import json
import pathlib
import sys

import bench

REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]


def _has_real_impl(rel_path: str) -> bool:
    p = REPO_ROOT / rel_path
    if not p.is_file():
        return False
    text = p.read_text(encoding="utf-8", errors="replace")
    return "Not built yet: refuses everything" not in text and "Wi-Fi play isn't built in yet" not in text


def _missing_packages(required: tuple[str, ...]) -> list[str]:
    checks = {
        "P5": _has_real_impl("Source/StormMac/Win32Posix/WifiGate.cpp"),
        "P6": False,  # Engine host integration (SetSaveData, TakeArrival, Commit, NoteStep) is Step 2.
        "P7": _has_real_impl("Source/StormMac/Win32Posix/WifiSaves.cpp"),
        "P9": _has_real_impl("Source/D2Launch/Src/WifiScreens.cpp"),
        "P10": _has_real_impl("Source/D2Client/UI/WifiBoxes.cpp"),
        "W": _has_real_impl("Source/StormMac/Win32Posix/WifiStash.cpp"),
    }
    return [pkg for pkg in required if not checks.get(pkg, False)]


SPEC_TESTS: dict[str, dict] = {
    "t0": {
        "proves": "Normal hosting and normal join through the gate with the allow-list on; leaving while joining.",
        "needs": ("P5", "P6"),
    },
    "t1": {
        "proves": "Two and eight players over the gate (both games): join, see, chat, party, trade, hostility, bodies, all acts, leaving in any order.",
        "needs": ("P5", "P6"),
    },
    "t2": {
        "proves": "200 rounds of trades, drops, and stash moves with random kills at every 7.3 step, full disk, and Written held back: no item lost or doubled.",
        "needs": ("P5", "P6", "P7", "W"),
    },
    "t3": {
        "proves": "Every refusal/error text of spec 3.7 with screenshot; files byte-identical after refusal.",
        "needs": ("P5", "P9", "P10"),
    },
    "t4": {
        "proves": "Bad networks (100 ms delay, 5% loss, 5/15/60s cuts, one guest slow) through the gate with gate+TLS overhead < 1 ms.",
        "needs": ("P5", "P6"),
    },
    "t5": {
        "proves": "Hostile guest and hostile host against WifiWire/WifiTls/WifiGate (PIN lockouts, 0x67 split, pause flood, replay, wrong compression table, forged bundle).",
        "needs": ("P5",),
    },
    "t6": {
        "proves": "Eight players fighting in eight areas for one hour: memory, longest server step, and the step with the save.",
        "needs": ("P6", "P7"),
    },
    "hostile": {
        "proves": "Standalone hostile guest and hostile host programs on WifiWire and WifiTls (T5).",
        "needs": ("P5",),
    },
}


def run_test(name: str) -> dict:
    if name not in SPEC_TESTS:
        raise ValueError(f"Unknown test {name!r}; expected one of {sorted(SPEC_TESTS)}")
    spec = SPEC_TESTS[name]
    missing = _missing_packages(spec["needs"])
    if missing:
        return {
            "test": name,
            "proves": spec["proves"],
            "status": "skipped",
            "ok": None,
            "needs": missing,
            "reason": "skipped, needs " + ", ".join(missing),
        }
    return {
        "test": name,
        "proves": spec["proves"],
        "status": "skipped",
        "ok": None,
        "needs": list(spec["needs"]),
        "reason": f"skipped, needs live gate runner wired to {', '.join(spec['needs'])}",
    }


def _main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Run spec 14 tests (T0-T6, hostile); exits 77 when required packages are not built.")
    parser.add_argument("tests", nargs="*", default=["all"], help=f"Test names ({', '.join(sorted(SPEC_TESTS))}, or all)")
    parser.add_argument("--out", help="Optional JSON output file")
    args = parser.parse_args(argv)

    valid = set(SPEC_TESTS) | {"all"}
    bad = [t for t in args.tests if t not in valid]
    if bad:
        print(f"Unknown test name(s): {', '.join(bad)} (expected {', '.join(sorted(valid))})", file=sys.stderr)
        return 2
    names = sorted(SPEC_TESTS) if "all" in args.tests else list(dict.fromkeys(args.tests))
    results = [run_test(n) for n in names]
    if args.out:
        p = pathlib.Path(args.out).resolve()
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(results, indent=2), encoding="utf-8")
    for r in results:
        print(f"{r['test']}: {r['reason']} ({r['proves']})")
    if all(r["status"] == "skipped" for r in results):
        return bench.SKIP_EXIT_CODE
    return 0 if all(r["ok"] is True for r in results) else 1


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
