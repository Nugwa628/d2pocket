# Wi-Fi Play Test Bench (`Source/StormMac/Win32Posix/Tests/wifi/`)

Headless multiplayer test harness for Diablo II 1.14d and Median XL 2012 on Linux.
Every run executes inside its own loopback-only network namespace (`unshare -rn`), uses SDL dummy video/audio drivers, copies character saves without modifying the source save folder, enforces at least 12 GiB of available memory, caps live clients at 10, and cleans up only its own spawned processes on exit, error, or `Ctrl-C`.

## Files

- `bench.py` — Module and CLI driver for 1–8 headless clients (`Bench`, `Client`, `BenchConfig`). Provides `start`, `start_guests_parallel`, `say`, `shot`, `wait_connected`, `wait_ingame`, `wait_log`, `kill`, `freeze`, `thaw`, `leave`, `restart_and_join`, and `stop_all`. Waits on real TCP sockets, screenshots, and log lines.
- `items.py` — Pure-stdlib `.d2s` parser and MPQ/Excel `.bin` table reader (`GameTables`, `read_d2s`, `parse_d2s`, `item_multiset`, `items_by_location`, `compare_players`). Reads item bit widths from the target game's `itemstatcost.bin`, `weapons.bin`, `armor.bin`, `misc.bin`, and `itemtypes.bin`, parses strictly to the last byte, and compares before/after multisets across players (lost, doubled, moved).
- `net.py` — Loopback traffic shaping inside the namespace using `tc netem` (`apply`, `cut`, `slow_guest`, `reset`, `show`, `measure_tcp`, `measure_udp`, `measure_ping`, `verify_effect`). Supports per-guest shaping by loopback IP (e.g. `127.0.0.2`) or TCP/UDP port, plus live measurement checks.
  `leave` fails when no save was written, when the client ends with an error, or when the Esc menu doesn't open.
- `scenarios.py` — Runnable proof scenarios (`d2_two`, `d2_eight`, `median_two`, `d2_two_net`), each self-contained so multiple scenarios can run side by side in separate output folders.
- `test_unit.py` — Offline `unittest` suite for `items.py`, `net.py`, and `bench.py` helpers (requires Pillow, no game files or root).

## Running

### Unit tests (no game data needed)

```sh
python3 -m unittest discover -s Source/StormMac/Win32Posix/Tests/wifi -p 'test_*.py' -v
```

### Environment variables (or matching CLI flags)

| Variable | CLI flag | Purpose |
|---|---|---|
| `D2BENCH_BIN` | `--bin` | Headless Linux `diablo2` executable |
| `D2BENCH_DATA_D2` | `--data-d2` | Diablo II 1.14d MPQ directory |
| `D2BENCH_DATA_MEDIAN` | `--data-median` | Median XL 2012 MPQ directory |
| `D2BENCH_SAVES` | `--saves` | Read-only folder with `.d2s` characters in `d2/` and `median/` |
| `D2BENCH_OUT` | `--out` | Output folder for client dirs, logs, screenshots, `result.json` |

If any required input is absent, `bench.py` and `scenarios.py` print what is missing and exit with `skipped` (exit code 77).

### Scenarios and CLI

```sh
export D2BENCH_BIN=/path/to/diablo2
export D2BENCH_DATA_D2=/path/to/d2-mpqs
export D2BENCH_DATA_MEDIAN=/path/to/median-mpqs
export D2BENCH_SAVES=/path/to/saves

python3 Source/StormMac/Win32Posix/Tests/wifi/scenarios.py d2_two     --out /tmp/out-d2-two
python3 Source/StormMac/Win32Posix/Tests/wifi/scenarios.py d2_eight   --out /tmp/out-d2-eight
python3 Source/StormMac/Win32Posix/Tests/wifi/scenarios.py median_two --out /tmp/out-median-two
python3 Source/StormMac/Win32Posix/Tests/wifi/scenarios.py d2_two_net --out /tmp/out-d2-two-net
```

Run scenarios side by side by giving each its own `--out` folder (each creates its own `unshare -rn` namespace; keep total concurrent clients <= 10).

Direct `bench.py`, `items.py`, and `net.py` invocations:

```sh
python3 Source/StormMac/Win32Posix/Tests/wifi/bench.py -n 2 --game d2 --out /tmp/out-ad-hoc
python3 Source/StormMac/Win32Posix/Tests/wifi/items.py "$D2BENCH_DATA_D2" /path/to/Char.d2s
unshare -rn sh -c 'ip link set lo up && python3 Source/StormMac/Win32Posix/Tests/wifi/net.py verify'
```

## What the item count can't see

`compare_players` counts everything in the character file: body, belt, inventory, cube, stash, cursor, sockets, mercenary, corpse, golem, plus stack amounts and gold.

- Items without a number (potions, gems, runes) are told apart by code only: one lost and another doubled reads as `moved`. When nobody traded, `moved` must be empty too.
- The same holds for numbered items that existed more than once beforehand. `ambiguous` lists them; give each player a character of its own to avoid them.
- Changed properties on an item that keeps its number are not reported.
- Items on the ground and in a shared stash file are not in the character file and are not read.
- Whether players see each other is not checked; the pictures are for the eye.

## Adding a Scenario

1. Add a function `run_<name>(cfg: bench.BenchConfig) -> dict` in `Source/StormMac/Win32Posix/Tests/wifi/scenarios.py` using `with bench.Bench(cfg) as b:`.
2. Use `b.start(...)`, `b.start_guests_parallel(...)`, `b.say(...)`, `b.shot(...)`, `b.wait_connected(...)`, `b.freeze(...)`/`b.thaw(...)`, `b.kill(...)`, `b.leave(...)`, `b.restart_and_join(...)`, and `net.apply(...)`/`net.slow_guest(...)`/`net.cut(...)` as needed; reset shaping in a `finally:` block.
3. Register the scenario in `SCENARIOS` in `scenarios.py` with its required game (`"d2"` or `"median"`), write a `result.json` into `cfg.out_dir`, and return the result dict.
