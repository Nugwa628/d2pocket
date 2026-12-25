# Wi-Fi Play Test Bench (`Source/StormMac/Win32Posix/Tests/wifi/`)

Headless multiplayer test harness for Diablo II 1.14d and Median XL 2012 on Linux.
Every run executes inside its own loopback-only network namespace (`unshare -rn`), uses SDL dummy video/audio drivers, copies character saves without modifying the source save folder, enforces at least 12 GiB of available memory, caps live clients at 10, and cleans up only its own spawned processes on exit, error, or `Ctrl-C`.

## Files

- `bench.py` — Module and CLI driver for 1–8 headless clients (`Bench`, `Client`, `BenchConfig`). Provides `start`, `start_guests_parallel`, `say`, `shot`, `wait_connected`, `wait_ingame`, `wait_log`, `kill`, `freeze`, `thaw`, `leave`, `restart_and_join`, and `stop_all`. Waits on real TCP sockets, screenshots, and log lines.
- `items.py` — Pure-stdlib `.d2s` parser and MPQ/Excel `.bin` table reader (`GameTables`, `read_d2s`, `parse_d2s`, `item_multiset`, `items_by_location`, `compare_players`). Reads item bit widths from the target game's `itemstatcost.bin`, `weapons.bin`, `armor.bin`, `misc.bin`, and `itemtypes.bin`, parses strictly to the last byte, and compares before/after multisets across players (lost, doubled, moved), and the properties of items that kept their number (changed).
- `net.py` — Loopback traffic shaping inside the namespace using `tc netem` (`apply`, `cut`, `slow_guest`, `reset`, `show`, `measure_tcp`, `measure_udp`, `measure_ping`, `verify_effect`). Supports per-guest shaping by loopback IP (e.g. `127.0.0.2`) or TCP/UDP port, plus live measurement checks.
  `leave` fails when no save was written, when the client ends with an error, or when the Esc menu doesn't open.
- `scenarios.py` — Runnable proof scenarios (`d2_two`, `d2_eight`, `median_two`, `d2_two_net`), each self-contained so multiple scenarios can run side by side in separate output folders.
- `relay.py` — Stands between client and server on loopback TCP and records both ways with times (`Relay`). A filter object per connection sees every piece before it goes on; `--upload pass|refuse` is the built-in one for the old character upload 0x6C, `--filter module:Class` puts in another. `read_recording` splits a recording into messages with their state, and raises unless every byte belongs to one.
- `wire.py` — Splits both streams into whole messages, by the size and code tables read from the game's own source.
- `hands.py` — Plays a running client from outside: reads units, items, panels and dialogs from its memory, and clicks and types through its script (`Hands`).
- `scenes.py` — The recorded scenes: joining and leaving, leaving while joining, items, trade, party, chat, waypoints, people, hiring, fight and death, fast clicking and fast pad use.
- `messages.py` — Makes the message table from recordings: seen, in which state, how long, busiest 1 s and 10 s, and what the source can send besides.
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

### Recording

```sh
python3 scenes.py d2 characters              # once per game: makes the two characters the scenes start with
python3 scenes.py d2 items trade             # any scenes; -h lists them
python3 relay.py --check OUT/d2/items/wire.jsonl
python3 messages.py OUT/d2/* OUT/median/* --notes NOTES.md --out MESSAGES.md
```

Each scene leaves `OUT/<game>/<scene>/wire.jsonl`, the characters and the pictures. A scene has two clients, `join_broken` up to three at once; run them side by side in separate calls, at most 10 clients in all. Recordings hold characters and must not go into git.

To record with a filter of your own, write a class with `feed(way, data) -> bytes` (`"C"` from the client, `"S"` from the server; raise `relay.Refused` to close the connection) and give `bench.BenchConfig(record=True, relay_args=("--filter", "module:Class"))`.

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
- Whether players see each other is not checked; the pictures are for the eye.

## Adding a Scenario

1. Add a function `run_<name>(cfg: bench.BenchConfig) -> dict` in `Source/StormMac/Win32Posix/Tests/wifi/scenarios.py` using `with bench.Bench(cfg) as b:`.
2. Use `b.start(...)`, `b.start_guests_parallel(...)`, `b.say(...)`, `b.shot(...)`, `b.wait_connected(...)`, `b.freeze(...)`/`b.thaw(...)`, `b.kill(...)`, `b.leave(...)`, `b.restart_and_join(...)`, and `net.apply(...)`/`net.slow_guest(...)`/`net.cut(...)` as needed; reset shaping in a `finally:` block.
3. Register the scenario in `SCENARIOS` in `scenarios.py` with its required game (`"d2"` or `"median"`), write a `result.json` into `cfg.out_dir`, and return the result dict.
