# Wi-Fi Play Test Bench (`Source/StormMac/Win32Posix/Tests/wifi/`)

Headless multiplayer test harness for Diablo II 1.14d and Median XL 2012 on Linux.
Every run executes inside its own loopback-only network, mount, and PID namespace (`unshare -rmnp --fork --mount-proc --kill-child`), uses SDL dummy video/audio drivers, copies character saves without modifying the source save folder, enforces at least 12 GiB of available memory, limits every child program to 4 GB and a wall-clock timeout, locks `--out`, caps live clients at 10, and ensures no game survives `Ctrl-C`, `SIGHUP`, or `SIGKILL`. Note: a plain `kill` (`SIGTERM`) sent to the PID seen outside is ignored inside the PID namespace (Linux PID 1 semantics); use `Ctrl-C` (`SIGINT`) or `kill -9` (`SIGKILL`).

## Files

- `bench.py` — Module and CLI driver for 1–8 headless clients (`Bench`, `Client`, `BenchConfig`). Provides `start`, `start_guests_parallel`, `say`, `shot`, `wait_connected`, `wait_ingame`, `wait_log`, `kill`, `freeze`, `thaw`, `leave`, `restart_and_join`, and `stop_all`. Waits on real TCP sockets, screenshots, and log lines.
- `items.py` — Pure-stdlib `.d2s` parser and MPQ/Excel `.bin` table reader (`GameTables`, `read_d2s`, `parse_d2s`, `item_multiset`, `items_by_location`, `compare_players`). Reads item bit widths from the target game's `itemstatcost.bin`, `weapons.bin`, `armor.bin`, `misc.bin`, and `itemtypes.bin`, parses strictly to the last byte, and compares before/after multisets across players (lost, doubled, moved), and the properties of items that kept their number (changed).
- `net.py` — Loopback traffic shaping inside the namespace using `tc netem` (`apply`, `cut`, `slow_guest`, `reset`, `show`, `measure_tcp`, `measure_udp`, `verify_effect`). Supports per-guest shaping by loopback IP (e.g. `127.0.0.2`) or TCP/UDP port, plus live measurement checks.
  `leave` fails when no save was written, when the client ends with an error, or when the Esc menu doesn't open.
- `scenarios.py` — Runnable proof scenarios (`d2_two`, `d2_eight`, `median_two`, `d2_two_net`), each self-contained so multiple scenarios can run side by side in separate output folders.
- `relay.py` — Stands between client and server on loopback TCP and records both ways with times (`Relay`). A filter object per connection sees every piece before it goes on (`feed(way, data)`) and may define `end(way)` to be notified when a stream closes; `--upload pass|refuse` is the built-in one for the old character upload 0x6C, `--filter module:Class` puts in another. `read_recording` splits a recording into messages with their state, and raises unless every byte belongs to one.
- `wire.py` — Splits both streams into whole messages, by the size and code tables read from the game's own source.
- `hands.py` — Plays a running client from outside: reads units, items, panels and dialogs from its memory, and clicks and types through its script (`Hands`).
- `scenes.py` — The recorded scenes: joining and leaving, leaving while joining, items, trade, party, chat, waypoints, people, hiring, fight and death, fast clicking and fast pad use.
- `messages.py` — Makes the message table from recordings: seen, in which state, how long, busiest 1 s and 10 s, and what the source can send besides.
- `run.py` — Unified one-command runner for 1–8 players with roles, game or mod (`--game`, `--mod`), network shaping (`--net`, `--delay-ms`, `--loss-pct`, `--slow-guest`, `--cut-sec`), per-player full disk (`--full-disk`, `--fill-disk`), kill-moment env (`--kill`), and scripts (`--script`). Makes a known in-game item move to catch old-save writeback, always writes `result.json` (with `passed`, `failed`, or `not_proven`), and deletes only marker-bearing folders directly inside `--out`.
- `disk.py` — Mounts a bounded `tmpfs` inside `unshare -rmn` for one player's folders (`mount_small_fs`, `SmallDisk`), verifies `statvfs` size and `ENOSPC` (`verify_full`), fills/frees space, and unmounts cleanly.
- `kill_moments.py` / `kill_probe.py` — Counts per-kind `D2_WIFI_KILL` moments (`write`, `sync`, `rename`, `message`) via per-PID logs (`MomentSweeper.count`), sweeps each moment with `SIGKILL`, verifies the exact moment struck, and runs a required file check (`--check`, otherwise reports `not_proven`, exit 3). `kill_probe.py` is the standalone reference/test program.
- `fuzz.py` — Discovers all `*Fuzz.cpp` targets from `cmake/wifi/*.cmake`, runs them in fixed-corpus or timed mode (pinned to one core, 4 GB + time limit, hidden display, own session so timeout ends the whole process group), sorts/deduplicates/keeps findings under `findings/<target>/<kind>/<hash>/`, requires `--record-build LANE_FOLDER` plus `--mbedtls-dir` (or `D2_MBEDTLS_DIR`) to prove handshake binary provenance (`WifiTls.cpp`, `WifiTls.h`, `WifiGateFuzz.cpp`, Mbed TLS config/library) before and after handshake runs, and reports `"run again"` unless a valid >=40-minute timed run with `runs > 0` proves the current sources with no finding ever recorded on them. Skipped targets exit 77 (never `"passed"`).
- `suite.py` — Spec 14 test registry (`t0`–`t6`, `hostile`); reports `"skipped, needs P..."` (exit 77, never `"passed"`) until required packages exist.
- `test_unit.py`, `test_part2.py`, `test_wire.py`, `test_messages.py` — Offline `unittest` and fault-injection suites (require Pillow, no game files or root).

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

### One-command runner, bad networks, full disk, kill moments, fuzzing, and spec 14 suite

```sh
# 2 or 8 players with one result.json (roles, game/mod, network, full disk, script):
python3 Source/StormMac/Win32Posix/Tests/wifi/run.py -n 2 --game d2 --out /tmp/out-2p
python3 Source/StormMac/Win32Posix/Tests/wifi/run.py -n 8 --game d2 --out /tmp/out-8p
python3 Source/StormMac/Win32Posix/Tests/wifi/run.py -n 3 --game d2 --net slow_guest --slow-guest Joinb --out /tmp/out-slow
python3 Source/StormMac/Win32Posix/Tests/wifi/run.py -n 2 --game d2 --full-disk Joinb:64K --script full_disk --out /tmp/out-full

# Verify namespace isolation, tc netem shaping, and small tmpfs ENOSPC directly:
unshare -rn  sh -c 'ip link set lo up && python3 Source/StormMac/Win32Posix/Tests/wifi/net.py isolate'
unshare -rn  sh -c 'ip link set lo up && python3 Source/StormMac/Win32Posix/Tests/wifi/net.py verify'
unshare -rmn sh -c 'ip link set lo up && python3 Source/StormMac/Win32Posix/Tests/wifi/disk.py verify'

# Kill at every named moment (D2_WIFI_KILL=count:<dir> then <kind>:<n>[:before|half|after[:<dir>]]):
python3 Source/StormMac/Win32Posix/Tests/wifi/kill_moments.py --work /tmp/kill-work --check 'test -s /tmp/kill-state/save.dat' -- python3 Source/StormMac/Win32Posix/Tests/wifi/kill_probe.py atomic /tmp/kill-state

# Fuzz targets (*Fuzz.cpp / cmake/wifi/) and 40-minute handshake checksum check:
python3 Source/StormMac/Win32Posix/Tests/wifi/fuzz.py --list
python3 Source/StormMac/Win32Posix/Tests/wifi/fuzz.py --build-dir /path/to/build/asan --work /tmp/fuzz-work --mode corpus
python3 Source/StormMac/Win32Posix/Tests/wifi/fuzz.py --mbedtls-dir /path/to/mbedtls --work /tmp/fuzz-work --record-build /path/to/lane
python3 Source/StormMac/Win32Posix/Tests/wifi/fuzz.py --mbedtls-dir /path/to/mbedtls --build-dir /path/to/lane/src/build/asan --work /tmp/fuzz-work --mode timed --seconds 60 --core 7
python3 Source/StormMac/Win32Posix/Tests/wifi/fuzz.py --mbedtls-dir /path/to/mbedtls --work /tmp/fuzz-work --check-handshake

# Spec 14 tests (exit 77 with "skipped, needs ..." until required packages are built):
python3 Source/StormMac/Win32Posix/Tests/wifi/suite.py all
```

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

### Recording

```sh
python3 scenes.py d2 characters              # once per game: makes the two characters the scenes start with
python3 scenes.py d2 items trade             # any scenes; -h lists them
python3 relay.py --check OUT/d2/items/wire.jsonl
python3 messages.py OUT/d2/* OUT/median/* --notes NOTES.md --out MESSAGES.md
```

Each scene leaves `OUT/<game>/<scene>/wire.jsonl`, the characters and the pictures. A scene has two clients, `join_broken` up to three at once; run them side by side in separate calls, at most 10 clients in all. Recordings hold characters and must not go into git.

To record with a filter of your own, write a class with `feed(way, data) -> bytes` (`"C"` from the client, `"S"` from the server; raise `relay.Refused` to close the connection) and optional `end(way)` (called when a stream ends), and give `bench.BenchConfig(record=True, relay_args=("--filter", "module:Class"))`.

Some steps of a scene (walking far, setting a quest) go through the game's own test hook on the host. `steps.json` holds their times, and `messages.py` leaves what the host sent meanwhile out of the rates.

The hook can stop a hosting game for good: it takes the game's lock and then the server's, the server thread takes them the other way round. `scenes.py` recognises that, says so and starts the scene again. Play without the hook doesn't do this.

## Changed items

`compare_players` lists under `changed` every item that kept its number but not its properties, with the values before and after. `normal` marks what play does by itself: durability, breaking, charges, stack size, identifying, filling sockets and so making a rune word. Any other change (stats, quality, affixes, level, an emptied socket, identified back to unidentified) makes `ok` false. That includes the few quest rewards that alter an item for good (sockets from Larzuk, a name from Anya, imbuing): a run that uses them has to expect them.

## What the item count can't see

`compare_players` counts everything in the character file: body, belt, inventory, cube, stash, cursor, sockets, mercenary, corpse, golem, plus stack amounts and gold.

- Items without a number (potions, gems, runes) are told apart by code only: one lost and another doubled reads as `moved`. When nobody traded, `moved` must be empty too.
- The same holds for numbered items that existed more than once beforehand. `ambiguous` lists them; give each player a character of its own to avoid them.
- Properties are compared only on items with a number.
- Items on the ground and in a shared stash file are not in the character file and are not read.
- `scenarios.py` pictures players rather than reading memory; `run.py` reads live `PLAYER` units via `Hands` and treats a visibility or memory-reader failure as a fault.
- With the legacy TCP connection, a whole-`lo` network cut (`net.cut` / `--net cut5`) also hits the host's own loopback connection to its server; use `--slow-guest` / `net.cut_guest` to target one guest only.

## Adding a Scenario

1. Add a function `run_<name>(cfg: bench.BenchConfig) -> dict` in `Source/StormMac/Win32Posix/Tests/wifi/scenarios.py` using `with bench.Bench(cfg) as b:`.
2. Use `b.start(...)`, `b.start_guests_parallel(...)`, `b.say(...)`, `b.shot(...)`, `b.wait_connected(...)`, `b.freeze(...)`/`b.thaw(...)`, `b.kill(...)`, `b.leave(...)`, `b.restart_and_join(...)`, and `net.apply(...)`/`net.slow_guest(...)`/`net.cut(...)` as needed; reset shaping in a `finally:` block.
3. Register the scenario in `SCENARIOS` in `scenarios.py` with its required game (`"d2"` or `"median"`), write a `result.json` into `cfg.out_dir`, and return the result dict.
