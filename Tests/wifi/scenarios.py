#!/usr/bin/env python3
"""Proof scenarios for the Wi-Fi test bench (runnable side by side in separate output folders)."""

import argparse
import json
import pathlib
import sys
import time

import bench
import items
import net


def _pick_saves(saves_dir: pathlib.Path, game: str, count: int) -> list[pathlib.Path]:
    found = sorted((saves_dir / game).glob("*.d2s"))
    if not found:
        raise bench.BenchError(f"No .d2s files found in {saves_dir / game}")
    return [found[i % len(found)] for i in range(count)]


def _start_items(client: bench.Client, tables: items.GameTables) -> items.ParsedSave:
    """What the client was given, not what lies on disk after joining: a loss while joining must show."""
    return items.parse_d2s(client.meta["start_save"], tables)


def _check_nothing_changed(clients: list[bench.Client], tables: items.GameTables) -> dict:
    """Nobody traded, dropped or used anything, so an item that moved is as wrong as one lost or doubled."""
    diff = items.compare_players(
        {c.name: _start_items(c, tables) for c in clients},
        {c.name: items.read_d2s(c.save_path, tables) for c in clients},
    )
    if not diff["ok"] or diff["moved"]:
        raise bench.BenchError(f"Item mismatch after leave: {_serialize_item_diff(diff)}")
    return diff


def _serialize_item_diff(diff: dict) -> dict:
    def fmt_key(k):
        return [k[0], None if k[1] is None else f"0x{k[1]:08x}"]

    return {
        "ok": diff["ok"],
        "lost": [{**e, "item": fmt_key(e["item"])} for e in diff["lost"]],
        "doubled": [{**e, "item": fmt_key(e["item"])} for e in diff["doubled"]],
        "moved": [{**e, "item": fmt_key(e["item"])} for e in diff["moved"]],
        "amounts": diff["amounts"],
        "ambiguous": [fmt_key(k) for k in diff["ambiguous"]],
    }


def run_two_players(cfg: bench.BenchConfig, *, game: str = "d2", delay_ms: float = 0.0, loss_pct: float = 0.0) -> dict:
    """Scenario (a): 2 clients join, guest leaves, host leaves, saves/items checked.

    That they see each other is left to whoever looks at the pictures; nothing here checks it.
    """
    t0 = time.monotonic()
    tables = items.GameTables.from_data_dir(cfg.data_dir_for(game))
    saves = _pick_saves(cfg.saves_dir, game, 2)
    net_report = None

    with bench.Bench(cfg) as b:
        try:
            if delay_ms > 0 or loss_pct > 0:
                net.apply(delay_ms=delay_ms, loss_pct=loss_pct)
                net_report = net.verify_effect(delay_ms=delay_ms, loss_pct=loss_pct)

            host = b.start("Hosta", role="host", game=game, save=saves[0], addr="127.0.0.1")
            shot_host_alone = b.shot(host, cfg.out_dir / "host_alone.png")

            guest = b.start("Joinb", role="guest", game=game, save=saves[1], addr="127.0.0.2")

            st_both = b.wait_connected([host, guest])
            # Wait one render cycle after join before capturing both viewpoints.
            shot_host_both = b.shot(host, cfg.out_dir / "host_sees_both.png")
            shot_guest_both = b.shot(guest, cfg.out_dir / "guest_sees_both.png")
            host_diff = round(bench.image_diff_ratio(shot_host_alone, shot_host_both), 4)

            b.leave(guest)
            b._wait_cond(lambda: bench.tcp_state(b.port)["estab_count"] == 1, 20.0, "host alone after guest leaves", [host])
            b.leave(host)
        finally:
            net.reset()

    after_host = items.read_d2s(host.save_path, tables)
    after_guest = items.read_d2s(guest.save_path, tables)
    diff = _check_nothing_changed([host, guest], tables)

    result = {
        "scenario": f"{game}_two" + (f"_d{int(delay_ms)}_l{int(loss_pct)}" if (delay_ms or loss_pct) else ""),
        "game": game,
        "duration_s": round(time.monotonic() - t0, 2),
        "connected": st_both["estab_count"],
        "net": net_report,
        "host_alone_vs_both_diff": host_diff,
        "shots": {
            "host_alone": str(shot_host_alone),
            "host_sees_both": str(shot_host_both),
            "guest_sees_both": str(shot_guest_both),
        },
        "saves": {
            "Hosta": {"bytes": after_host.size, "items": sum(items.item_multiset(after_host).values())},
            "Joinb": {"bytes": after_guest.size, "items": sum(items.item_multiset(after_guest).values())},
        },
        "item_diff": _serialize_item_diff(diff),
        "ok": True,
    }
    (cfg.out_dir / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    return result


def run_eight_players(cfg: bench.BenchConfig, *, game: str = "d2") -> dict:
    """Scenario (b): 8 clients connect, 1 guest is killed, 7 go on, killed guest joins again, all leave, items counted."""
    t0 = time.monotonic()
    names = ["Hosta", "Joinb", "Joinc", "Joind", "Joine", "Joinf", "Joing", "Joinh"]
    tables = items.GameTables.from_data_dir(cfg.data_dir_for(game))
    saves = _pick_saves(cfg.saves_dir, game, len(names))

    with bench.Bench(cfg) as b:
        host = b.start(names[0], role="host", game=game, save=saves[0], addr="127.0.0.1")
        guests = b.start_guests_parallel(names[1:], game=game, saves=saves[1:])
        st_all = b.wait_connected(len(names))

        shot_host_8 = b.shot(host, cfg.out_dir / "host_all8.png")
        shot_joinc_8 = b.shot(guests[1], cfg.out_dir / "joinc_all8.png")

        victim = guests[0]
        others = [host, *guests[1:]]
        b.kill(victim)
        b._wait_cond(
            lambda: bench.tcp_state(b.port)["estab_count"] == len(others),
            25.0,
            f"{len(others)} connections after killing {victim.name}",
            others,
        )
        # Each of the remaining 7 must still draw a game picture; that the host still serves them shows when they save below.
        shot_host_7 = b.shot(host, cfg.out_dir / "host_after_kill.png")
        shot_joinc_7 = b.shot(guests[1], cfg.out_dir / "joinc_after_kill.png")
        for c in others:
            b.wait_ingame(c, timeout=20.0)
        alive_after_kill = [c.name for c in others if c.alive()]
        if len(alive_after_kill) != len(others):
            raise bench.BenchError(f"Expected {len(others)} surviving clients, got {alive_after_kill}")

        b.restart_and_join(victim)
        st_rejoin = b.wait_connected(len(names))
        shot_host_rejoin = b.shot(host, cfg.out_dir / "host_after_rejoin.png")
        shot_victim_rejoin = b.shot(victim, cfg.out_dir / "joinb_after_rejoin.png")

        for c in reversed(guests):
            b.leave(c)
        b.leave(host)

    diff = _check_nothing_changed([host, *guests], tables)

    result = {
        "scenario": f"{game}_eight",
        "game": game,
        "duration_s": round(time.monotonic() - t0, 2),
        "connected_initial": st_all["estab_count"],
        "alive_after_kill": len(alive_after_kill),
        "connected_after_rejoin": st_rejoin["estab_count"],
        "item_diff": _serialize_item_diff(diff),
        "shots": {
            "host_all8": str(shot_host_8),
            "joinc_all8": str(shot_joinc_8),
            "host_after_kill": str(shot_host_7),
            "joinc_after_kill": str(shot_joinc_7),
            "host_after_rejoin": str(shot_host_rejoin),
            "joinb_after_rejoin": str(shot_victim_rejoin),
        },
        "ok": True,
    }
    (cfg.out_dir / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    return result


SCENARIOS = {
    "d2_two": ("d2", lambda cfg: run_two_players(cfg, game="d2")),
    "d2_eight": ("d2", lambda cfg: run_eight_players(cfg, game="d2")),
    "median_two": ("median", lambda cfg: run_two_players(cfg, game="median")),
    "d2_two_net": ("d2", lambda cfg: run_two_players(cfg, game="d2", delay_ms=100.0, loss_pct=5.0)),
}


def _main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Run a Wi-Fi bench proof scenario in its own loopback-only netns.")
    parser.add_argument("scenario", choices=sorted(SCENARIOS.keys()), help="Scenario to execute")
    bench.add_common_args(parser)
    args = parser.parse_args(argv)

    game, fn = SCENARIOS[args.scenario]
    try:
        cfg = bench.BenchConfig.from_args(args, need_games=(game,))
    except bench.BenchSkipped as exc:
        print(exc)
        return bench.SKIP_EXIT_CODE

    bench.ensure_loopback_netns([__file__, *argv])
    (cfg.out_dir / "result.json").unlink(missing_ok=True)
    res = fn(cfg)
    print(json.dumps(res, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
