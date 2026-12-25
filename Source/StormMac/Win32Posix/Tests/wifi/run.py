#!/usr/bin/env python3
"""One command for N-player Wi-Fi bench runs: roles, game/mod, network, full disk, script, unified result.json."""

import argparse
import concurrent.futures
import json
import os
import pathlib
import signal
import struct
import sys
import time

import bench
import disk
import items
import kill_moments
import net

DEFAULT_NAMES = ["Hosta", "Joinb", "Joinc", "Joind", "Joine", "Joinf", "Joing", "Joinh"]
BUILTIN_SCRIPTS = ("join_leave", "walk", "kill_rejoin", "cut_recover", "full_disk", "idle")


def _check_expected_change(before: items.ParsedSave, after: items.ParsedSave, change: dict) -> str | None:
    if change["kind"] == "location_move":
        src_loc, dst_loc, code = change["from"], change["to"], change["code"]
        b_src = change.get("before_src")
        b_dst = change.get("before_dst")
        if b_src is None or b_dst is None:
            b_locs = items.items_by_location(before)
            b_src = sum(cnt for (c, _), cnt in b_locs.get(src_loc, {}).items() if c == code)
            b_dst = sum(cnt for (c, _), cnt in b_locs.get(dst_loc, {}).items() if c == code)
        a_locs = items.items_by_location(after)
        a_src = sum(cnt for (c, _), cnt in a_locs.get(src_loc, {}).items() if c == code)
        a_dst = sum(cnt for (c, _), cnt in a_locs.get(dst_loc, {}).items() if c == code)
        if a_src != b_src - 1 or a_dst != b_dst + 1:
            return f"expected {code} moved {src_loc}->{dst_loc} ({src_loc}: {b_src}->{a_src}, {dst_loc}: {b_dst}->{a_dst})"
    elif change["kind"] == "dropped":
        code = change["code"]
        b_cnt = change.get("before_count")
        if b_cnt is None:
            b_cnt = sum(cnt for (c, _), cnt in items.item_multiset(before).items() if c == code)
        a_cnt = sum(cnt for (c, _), cnt in items.item_multiset(after).items() if c == code)
        if a_cnt != b_cnt - 1:
            return f"expected 1 {code} dropped ({b_cnt}->{a_cnt})"
    return None


def evaluate_run(
    players: list[dict],
    tables: items.GameTables,
    *,
    allow_moved: bool = False,
    allow_empty_items: bool = False,
    extra_faults: list[dict] | None = None,
    not_proven: list[dict] | None = None,
    run_aborted: bool = False,
) -> dict:
    """Compares what was asked for with what was seen; returns status passed | failed | not_proven."""
    faults: list[dict] = list(extra_faults or [])
    unproven: list[dict] = list(not_proven or [])
    expected_n = len(players)
    joined_names = [p["name"] for p in players if p.get("joined") and p.get("ingame", False)]
    if not run_aborted and len(joined_names) != expected_n:
        for p in players:
            if p["name"] not in joined_names:
                faults.append({"kind": "missing_player", "player": p["name"], "detail": f"{p['name']} did not join/reach in-game"})

    # Order players by death time when run aborted so the first dead process is reported first.
    ordered = sorted(players, key=lambda p: (0 if p.get("died_at") is not None else 1, p.get("died_at") or 0.0))

    before_parsed: dict[str, items.ParsedSave] = {}
    after_parsed: dict[str, items.ParsedSave] = {}
    saves_report: dict[str, dict] = {}
    verdicts_report: dict[str, dict] = {}
    expected_drops: dict[tuple[str, str], int] = {}

    for p in ordered:
        nm = p["name"]
        rc = p.get("exit_code")
        verdicts_report[nm] = {
            "transport": p.get("transport", "tcp-legacy"),
            "join": "connected" if p.get("joined") else "failed",
            "gate": "skipped, needs P5",
        }

        # When a run stopped early due to crash/hang/timeout, only judge players with a real exit code; others are not_checked.
        if run_aborted and rc is None:
            saves_report[nm] = {"status": "not_checked", "path": str(p["save_path"])}
            continue

        kill_req = p.get("kill_requested")
        kill_struck = bool(p.get("kill_struck", False))
        kill_exp_name = p.get("kill_expected_name")
        kill_entry = p.get("kill_struck_entry")
        if kill_struck and kill_entry is not None:
            if not kill_entry[2] or (kill_exp_name and kill_entry[2] != kill_exp_name):
                kill_struck = False
        full_disk_exp = bool(p.get("full_disk_expected", False))
        left_ok = bool(p.get("left_properly", False))

        if p.get("visibility_error"):
            faults.append({"kind": "visibility_check_failed", "player": nm, "detail": str(p["visibility_error"])})
        elif not run_aborted and p.get("joined") and p.get("seen_players") is None:
            faults.append({"kind": "visibility_check_failed", "player": nm, "detail": f"visible player count not read for {nm}"})
        elif not run_aborted and p.get("joined") and p["seen_players"] < expected_n:
            faults.append({"kind": "missing_player", "player": nm, "detail": f"{nm} saw {p['seen_players']}/{expected_n} players"})

        if kill_req:
            if rc in (-signal.SIGKILL, 128 + signal.SIGKILL) and kill_struck:
                allowed_rc = {-signal.SIGKILL, 128 + signal.SIGKILL}
            elif p.get("kill_built_without_points"):
                unproven.append({"kind": "kill_not_proven", "player": nm, "detail": "not proven: built without kill points"})
                allowed_rc = {0}
            elif rc in (-signal.SIGKILL, 128 + signal.SIGKILL) and not kill_struck:
                faults.append({"kind": "wrong_moment", "player": nm, "detail": f"SIGKILL did not match requested moment {kill_req} (logged={p.get('kill_struck_entry')})"})
                allowed_rc = {-signal.SIGKILL, 128 + signal.SIGKILL}
            else:
                faults.append({"kind": "not_killed", "player": nm, "detail": f"expected SIGKILL at {kill_req}, got exit {rc} (struck={kill_struck})"})
                allowed_rc = {-signal.SIGKILL, 128 + signal.SIGKILL}
        else:
            allowed_rc = {0}

        if rc is not None and rc not in allowed_rc:
            faults.append({"kind": "crashed_process", "player": nm, "detail": f"{nm} exited with code {rc} (expected {sorted(allowed_rc)})"})
        elif rc is None and not run_aborted:
            faults.append({"kind": "crashed_process", "player": nm, "detail": f"{nm} did not exit cleanly"})

        if run_aborted:
            saves_report[nm] = {"status": "not_checked", "path": str(p["save_path"])}
            continue

        # A.2 & 7: full-disk checks (including disk_never_filled -> not_proven).
        allow_unmodified = False
        if kill_req and kill_struck:
            allow_unmodified = True
        elif full_disk_exp:
            if not p.get("full_disk_still_full", False):
                faults.append({"kind": "disk_not_full", "player": nm, "detail": f"{nm} disk was no longer full after leaving"})
            elif not left_ok:
                faults.append({"kind": "did_not_leave", "player": nm, "detail": f"{nm} did not leave properly before full-disk check"})
            elif p.get("save_attempt_seen", False):
                allow_unmodified = True
            else:
                allow_unmodified = True
                unproven.append({"kind": "save_attempt_not_proven", "player": nm, "detail": "save attempt not proven"})
        else:
            if p.get("full_disk") and not p.get("full_disk_ever_filled", False):
                unproven.append({"kind": "disk_never_filled", "player": nm, "detail": f"{nm} had --full-disk mounted but never filled"})
            if not left_ok and not kill_req and p.get("joined"):
                faults.append({"kind": "did_not_leave", "player": nm, "detail": f"{nm} exited without leaving cleanly"})

        save_path = pathlib.Path(p["save_path"])
        save_entry = {
            "status": "checked",
            "path": str(save_path),
            "exists": save_path.is_file(),
            "readable": False,
            "modified": bool(p.get("save_modified", False)),
            "bytes": 0,
            "items": 0,
            "gold": 0,
            "valid": False,
            "error": None,
        }
        if not p.get("save_modified", False) and not allow_unmodified:
            faults.append({"kind": "save_not_written", "player": nm, "detail": f"{nm} save file was not updated on leave"})
        try:
            before_parsed[nm] = items.parse_d2s(p["start_save"], tables)
        except Exception as exc:
            faults.append({"kind": "unreadable_save", "player": nm, "detail": f"start save unreadable: {exc}"})
        try:
            raw = save_path.read_bytes()
            save_entry["bytes"] = len(raw)
            parsed = items.parse_d2s(raw, tables)
            save_entry["readable"] = True
            save_entry["valid"] = True
            n_items = sum(items.item_multiset(parsed).values())
            save_entry["items"] = n_items
            save_entry["gold"] = parsed.gold
            after_parsed[nm] = parsed
            if n_items == 0 and not allow_empty_items:
                faults.append({"kind": "empty_items", "player": nm, "detail": f"{nm} save has an empty item list"})
        except Exception as exc:
            save_entry["error"] = str(exc)
            faults.append({"kind": "unreadable_save", "player": nm, "detail": f"{save_path.name}: {exc}"})

        exp_ch = p.get("expected_change")
        if exp_ch and nm in before_parsed and nm in after_parsed:
            err = _check_expected_change(before_parsed[nm], after_parsed[nm], exp_ch)
            if err:
                faults.append({"kind": "old_save_written_back", "player": nm, "detail": err})
            elif exp_ch["kind"] == "dropped":
                expected_drops[(nm, exp_ch["code"])] = expected_drops.get((nm, exp_ch["code"]), 0) + 1
        saves_report[nm] = save_entry

    item_report: dict
    if run_aborted:
        item_report = {"status": "not_checked"}
    elif len(before_parsed) == expected_n and len(after_parsed) == expected_n and expected_n > 0:
        diff = items.compare_players(before_parsed, after_parsed)
        item_report = bench.serialize_item_diff(diff)
        unexpected_lost = []
        expected_lost = []
        for e in item_report["lost"]:
            key = (e["player"], e["item"][0])
            if expected_drops.get(key, 0) >= e["count"]:
                expected_drops[key] -= e["count"]
                expected_lost.append(e)
                continue
            unexpected_lost.append(e)
            faults.append({"kind": "item_lost", "player": e["player"], "detail": str(e)})
        item_report["lost"] = unexpected_lost
        if expected_lost:
            item_report["expected_lost"] = expected_lost
        for e in item_report["doubled"]:
            faults.append({"kind": "item_doubled", "player": e["player"], "detail": str(e)})
        if not allow_moved:
            for e in item_report["moved"]:
                faults.append({"kind": "item_moved", "player": e["from"], "detail": str(e)})
        for e in item_report["changed"]:
            if not e.get("normal", False):
                faults.append({"kind": "item_changed", "player": e["player"], "detail": str(e)})
        for e in item_report["amounts"]:
            faults.append({"kind": "item_amount_changed", "player": None, "detail": str(e)})
        item_report["ok"] = (
            not item_report["lost"]
            and not item_report["doubled"]
            and (allow_moved or not item_report["moved"])
            and not any(not e.get("normal", False) for e in item_report["changed"])
            and not item_report["amounts"]
        )
    else:
        item_report = {"ok": False, "error": "could not compare items because one or more saves were unreadable"}

    if faults:
        status = "failed"
    elif unproven:
        status = "not_proven"
    else:
        status = "passed"
    return {
        "ok": status == "passed",
        "status": status,
        "joined": {"expected": expected_n, "actual": len(joined_names), "players": joined_names, "ok": len(joined_names) == expected_n},
        "verdicts": verdicts_report,
        "saves": saves_report,
        "items": item_report,
        "faults": faults,
        "not_proven": unproven,
    }


def _validate_net_options(net_preset: str, delay_ms: float, jitter_ms: float, loss_pct: float, cut_sec: float, slow_guest: str | None) -> tuple[float, float, float, float, bool]:
    preset = net.PRESETS[net_preset]
    eff_delay = delay_ms if delay_ms > 0 else preset["delay_ms"]
    eff_jitter = jitter_ms if jitter_ms > 0 else preset["jitter_ms"]
    eff_loss = loss_pct if loss_pct > 0 else preset["loss_pct"]
    eff_cut = cut_sec if cut_sec > 0 else preset["cut_s"]
    single_guest = bool(slow_guest or preset["single_guest"])
    if slow_guest and eff_delay <= 0 and eff_loss <= 0 and eff_cut <= 0:
        raise ValueError("--slow-guest requires non-zero delay, loss, or cut (e.g. --net slow_guest or --delay-ms 100)")
    if eff_jitter > 0 and eff_delay <= 0:
        raise ValueError("--jitter-ms requires --delay-ms > 0")
    return eff_delay, eff_jitter, eff_loss, eff_cut, single_guest


def _parse_player_specs(args: argparse.Namespace, saves_dir: pathlib.Path) -> list[dict]:
    if args.player:
        specs = []
        for idx, raw in enumerate(args.player):
            parts = raw.split(":")
            if len(parts) < 2 or parts[0] not in ("host", "guest"):
                raise ValueError(f"Invalid --player {raw!r}; expected host|guest:Name[:k=v...]")
            name = bench.validate_player_name(parts[1])
            sp = {"role": parts[0], "name": name, "game": args.game, "env": {}}
            for kv in parts[2:]:
                if "=" not in kv:
                    raise ValueError(f"Invalid --player option {kv!r} in {raw!r}")
                k, v = kv.split("=", 1)
                if k == "save":
                    sp["save"] = pathlib.Path(v).resolve()
                elif k == "addr":
                    sp["addr"] = v
                elif k == "disk":
                    sp["disk_bytes"] = disk.parse_size(v)
                elif k == "kill":
                    if not v.startswith("count:"):
                        spec_str, exp_name = (v.split("@", 1) + [None])[:2]
                        kill_moments.parse_spec(spec_str)
                        sp["env"][kill_moments.ENV_VAR] = spec_str
                        sp["kill_requested"] = spec_str
                        sp["kill_expected_name"] = exp_name or None
                    else:
                        sp["env"][kill_moments.ENV_VAR] = v
                        sp["kill_requested"] = None
                else:
                    raise ValueError(f"Unknown --player option {k!r}")
            sp.setdefault("addr", "127.0.0.1" if sp["role"] == "host" else f"127.0.0.{idx + 1}")
            specs.append(sp)
    else:
        n = args.players
        roles = args.roles.split(",") if args.roles else ["host"] + ["guest"] * (n - 1)
        if len(roles) != n or any(r not in ("host", "guest") for r in roles):
            raise ValueError(f"--roles must have {n} entries of host/guest")
        saves = bench.pick_saves(saves_dir, args.game, n)
        specs = []
        for idx in range(n):
            role = roles[idx]
            specs.append({
                "name": bench.validate_player_name(DEFAULT_NAMES[idx]),
                "role": role,
                "game": args.game,
                "save": saves[idx],
                "addr": "127.0.0.1" if role == "host" else f"127.0.0.{idx + 1}",
                "env": {},
            })

    for fd_spec in args.full_disk or []:
        if ":" not in fd_spec:
            raise ValueError(f"Invalid --full-disk {fd_spec!r}; expected Player:Size (e.g. Joinb:64K)")
        nm, sz = fd_spec.split(":", 1)
        matched = [s for s in specs if s["name"] == nm]
        if not matched:
            raise ValueError(f"--full-disk names unknown player {nm!r}")
        matched[0]["disk_bytes"] = disk.parse_size(sz)

    for k_spec in args.kill or []:
        if ":" not in k_spec:
            raise ValueError(f"Invalid --kill {k_spec!r}; expected Player:Spec")
        nm, val = k_spec.split(":", 1)
        matched = [s for s in specs if s["name"] == nm]
        if not matched:
            raise ValueError(f"--kill names unknown player {nm!r}")
        if not val.startswith("count:"):
            spec_str, exp_name = (val.split("@", 1) + [None])[:2]
            kill_moments.parse_spec(spec_str)
            matched[0]["kill_requested"] = spec_str
            matched[0]["kill_expected_name"] = exp_name or None
            matched[0]["env"][kill_moments.ENV_VAR] = spec_str
        else:
            matched[0]["env"][kill_moments.ENV_VAR] = val

    return specs


def _load_script_actions(script_arg: str) -> list[dict]:
    if script_arg in BUILTIN_SCRIPTS:
        if script_arg == "join_leave":
            return [{"action": "wait", "seconds": 0.2}]
        if script_arg == "idle":
            return [{"action": "wait", "seconds": 1.5}]
        if script_arg == "walk":
            return [{"action": "walk", "seconds": 3.0}]
        if script_arg == "kill_rejoin":
            return [{"action": "kill", "player": "first_guest"}, {"action": "wait", "seconds": 1.0}, {"action": "rejoin", "player": "first_guest"}]
        if script_arg == "cut_recover":
            return [{"action": "cut", "seconds": 5.0}, {"action": "wait", "seconds": 1.0}]
        if script_arg == "full_disk":
            return [{"action": "fill_disk", "player": "first_full_disk"}, {"action": "verify_full", "player": "first_full_disk"}]
    p = pathlib.Path(script_arg)
    if not p.is_file():
        raise ValueError(f"Unknown script {script_arg!r} (expected one of {BUILTIN_SCRIPTS} or a script file path)")
    text = p.read_text(encoding="utf-8").strip()
    if text.startswith("["):
        return json.loads(text)
    actions = []
    for raw in text.splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        parts = line.split()
        act = parts[0]
        if act in ("wait", "walk", "cut"):
            actions.append({"action": act, "seconds": float(parts[1]) if len(parts) > 1 else 1.0, "player": parts[2] if len(parts) > 2 else None})
        elif act in ("kill", "rejoin", "freeze", "thaw", "shot", "fill_disk", "free_disk", "verify_full"):
            actions.append({"action": act, "player": parts[1] if len(parts) > 1 else "first_guest"})
        elif act == "say":
            actions.append({"action": "say", "player": parts[1], "text": " ".join(parts[2:])})
        else:
            raise ValueError(f"Unknown script command {act!r} in {p}")
    return actions


def _resolve_player(clients: list[bench.Client], token: str | None) -> bench.Client:
    if token in (None, "host"):
        return next(c for c in clients if c.role == "host")
    if token == "first_guest":
        guests = [c for c in clients if c.role == "guest"]
        if not guests:
            raise bench.BenchError("Script asked for first_guest but there are no guests")
        return guests[0]
    if token == "first_full_disk":
        fds = [c for c in clients if c.small_disk is not None]
        if not fds:
            raise bench.BenchError("Script asked for first_full_disk but no player has --full-disk")
        return fds[0]
    for c in clients:
        if c.name == token:
            return c
    raise bench.BenchError(f"Unknown player {token!r} in script")


def _free_inv_cell(h) -> tuple[int, int] | None:
    cols, rows = struct.unpack("<BB", h.mem(h.sym("D2Client::UI::Inv::pInventoryGridScreenCoordinated"), 2))
    if cols == 0 or rows == 0:
        return None
    used = set()
    for it in h.items(page="inventory"):
        for dx in range(it.width):
            for dy in range(it.height):
                used.add((it.col + dx, it.row + dy))
    for r in range(rows):
        for c in range(cols):
            if (c, r) not in used:
                return c, r
    return None


def _make_known_world_change(b: bench.Bench, client: bench.Client) -> dict:
    """Opens inventory FIRST, reads pre-change counts, and moves one belt item into inventory (preserving total items)."""
    import hands
    h = hands.Hands(b, client)
    # Open inventory before reading grid dimensions (pInventoryGridScreenCoordinated is 0x0 until open).
    h.panel("inventory", "i")
    try:
        belt_items = h.items(mode=2)
        cell = _free_inv_cell(h)
        if belt_items and cell is not None:
            it = belt_items[0]
            before_belt = sum(1 for x in belt_items if x.code == it.code)
            before_inv = sum(1 for x in h.items(page="inventory") if x.code == it.code)
            slot_x = 437 + 31 * (it.col % 4)
            h.click(slot_x, 577, pause=0.2)
            h.wait("belt item on cursor", lambda: h.items(mode=4), 5.0)
            moved_code = h.items(mode=4)[0].code
            h.lay("inventory", *cell)
            return {
                "kind": "location_move",
                "from": "belt",
                "to": "inventory",
                "code": moved_code,
                "before_src": before_belt,
                "before_dst": before_inv,
            }
        inv_items = h.items(page="inventory")
        if inv_items:
            it = inv_items[0]
            before_cnt = sum(1 for x in h.items() if x.code == it.code)
            h.grab(it)
            h.click(150, 330, pause=0.2)
            h.empty()
            return {"kind": "dropped", "code": it.code, "before_count": before_cnt}
        raise bench.BenchError(f"{client.name} has no belt or inventory item to make a verifiable world change")
    finally:
        if client.alive() and "inventory" in h.open_panels():
            h.panel("inventory", "i", want=False)


def _sleep_until(seconds: float, deadline: float, phase: str) -> None:
    target = time.monotonic() + max(0.0, seconds)
    while True:
        now = time.monotonic()
        if now >= deadline:
            raise TimeoutError(f"Run time limit exceeded during {phase}")
        if now >= target:
            return
        time.sleep(min(0.1, target - now, deadline - now))


def execute_run(
    cfg: bench.BenchConfig,
    specs: list[dict],
    *,
    game: str = "d2",
    net_preset: str = "clean",
    delay_ms: float = 0.0,
    jitter_ms: float = 0.0,
    loss_pct: float = 0.0,
    slow_guest_name: str | None = None,
    cut_sec: float = 0.0,
    script: str = "join_leave",
    fill_disk_players: list[str] | None = None,
    clean_dirs: bool = False,
    result_path: pathlib.Path | None = None,
    allow_moved: bool = False,
    verify_world_change: bool = True,
    timeout: float = 180.0,
) -> dict:
    """Runs N players inside the isolated namespace and always writes one unified result.json after acquiring --out lock."""
    t_start = time.monotonic()
    deadline = t_start + timeout
    step_times: list[dict] = []
    extra_faults: list[dict] = []
    not_proven: list[dict] = []
    if not verify_world_change:
        not_proven.append({"kind": "world_change_skipped", "player": None, "detail": "--no-world-change skipped save-freshness proof"})

    def mark_step(label: str, t0: float, extra: dict | None = None) -> None:
        entry = {"step": label, "ms": round((time.monotonic() - t0) * 1000.0, 1)}
        if extra:
            entry.update(extra)
        step_times.append(entry)

    def check_timeout(phase: str) -> None:
        if time.monotonic() >= deadline:
            raise TimeoutError(f"Run time limit ({timeout}s) exceeded during {phase}")

    eff_delay, eff_jitter, eff_loss, eff_cut, single_guest = _validate_net_options(
        net_preset, delay_ms, jitter_ms, loss_pct, cut_sec, slow_guest_name
    )
    actions = _load_script_actions(script)

    mem_samples: dict[str, dict] = {}
    window_metrics: dict | None = None
    net_report: dict = {
        "preset": net_preset,
        "delay_ms": eff_delay,
        "jitter_ms": eff_jitter,
        "loss_pct": eff_loss,
        "cut_s": eff_cut,
        "slow_guest": slow_guest_name,
        "isolation": None,
        "verified": None,
    }
    disk_report: dict[str, dict] = {}
    state_by_name: dict[str, dict] = {
        sp["name"]: {
            "name": sp["name"],
            "role": sp["role"],
            "addr": sp["addr"],
            "save_path": cfg.out_dir / sp["name"] / "data" / "Diablo II" / "Save" / f"{sp['name']}.d2s",
            "start_save": b"",
            "joined": False,
            "ingame": False,
            "left_properly": False,
            "seen_players": None,
            "visibility_error": None,
            "exit_code": None,
            "died_at": None,
            "save_modified": False,
            "save_attempt_seen": False,
            "full_disk": sp.get("disk_bytes") is not None,
            "full_disk_expected": False,
            "full_disk_ever_filled": False,
            "full_disk_still_full": False,
            "kill_requested": sp.get("kill_requested"),
            "kill_expected_name": sp.get("kill_expected_name"),
            "kill_struck": False,
            "kill_struck_entry": None,
            "kill_built_without_points": False,
            "expected_change": None,
        }
        for sp in specs
    }

    clients: list[bench.Client] = []
    out_file = result_path or (cfg.out_dir / "result.json")
    eval_res: dict | None = None
    run_aborted = False
    tables: items.GameTables | None = None

    with bench.Bench(cfg) as b:
        # Remove stale result.json only AFTER holding the per-out lock.
        out_file.unlink(missing_ok=True)
        try:
            t0 = time.monotonic()
            try:
                net_report["isolation"] = net.verify_isolation()
            except net.NetError as exc:
                net_report["isolation"] = {"ok": False, "error": str(exc)}
                extra_faults.append({"kind": "isolation_breach", "player": None, "detail": str(exc)})
            mark_step("verify_isolation", t0)

            tables = items.GameTables.from_data_dir(cfg.data_dir_for(game))

            # Empty _kill_logs before each run so reused PIDs in the PID namespace never match stale logs.
            kill_root = cfg.out_dir / "_kill_logs"
            for p in kill_root.glob("*/kill-*.log"):
                p.unlink()
            for sp in specs:
                kr = sp.get("kill_requested")
                if kr:
                    kdir = kill_root / sp["name"]
                    kdir.mkdir(parents=True, exist_ok=True)
                    ks = kill_moments.parse_spec(kr)
                    sp["env"][kill_moments.ENV_VAR] = kill_moments.format_spec(ks.kind, ks.index, ks.when, log_dir=kdir)

            if (eff_delay > 0 or eff_loss > 0) and not single_guest:
                t0 = time.monotonic()
                net.apply(delay_ms=eff_delay, jitter_ms=eff_jitter, loss_pct=eff_loss)
                try:
                    net_report["verified"] = net.verify_effect(delay_ms=eff_delay, loss_pct=eff_loss)
                except net.NetError as exc:
                    extra_faults.append({"kind": "netem_ineffective", "player": None, "detail": str(exc)})
                mark_step("net_apply", t0)

            t0 = time.monotonic()
            rem = max(5.0, deadline - time.monotonic())
            clients = b.start_all_players(specs, game=game, timeout=min(60.0, rem))
            for c in clients:
                st = state_by_name[c.name]
                if st["kill_requested"]:
                    c.meta["may_die_by_kill"] = True
                st["save_path"] = c.save_path
                st["start_save"] = c.meta["start_save"]
                st["joined"] = True
                st["ingame"] = True
                if c.small_disk is not None:
                    disk_report[c.name] = {"mounted": True, **c.small_disk.stats()}
            mark_step("start_all_players", t0, {"players": len(clients)})
            check_timeout("start_all_players")

            if single_guest and (eff_delay > 0 or eff_loss > 0):
                t0 = time.monotonic()
                target_guest = _resolve_player(clients, slow_guest_name or "first_guest")
                net_report["slow_guest"] = target_guest.name
                net.slow_guest(addr=target_guest.addr, delay_ms=eff_delay, jitter_ms=eff_jitter, loss_pct=eff_loss)
                try:
                    shaped = net.verify_effect(delay_ms=eff_delay, loss_pct=eff_loss, host=target_guest.addr)
                    other_addr = next(
                        (c.addr for c in clients if c.role == "guest" and c.addr != target_guest.addr),
                        next((c.addr for c in clients if c.addr != target_guest.addr), "127.0.0.99"),
                    )
                    other_tcp = net.measure_tcp(host=other_addr, count=4)
                    net_report["verified"] = {"shaped": shaped, "other": other_tcp}
                    if eff_delay >= 40 and other_tcp["median_ms"] is not None and other_tcp["median_ms"] > 25.0:
                        raise net.NetError(f"slow_guest leaked delay onto {other_addr}: {other_tcp['median_ms']}ms")
                except net.NetError as exc:
                    extra_faults.append({"kind": "netem_ineffective", "player": target_guest.name, "detail": str(exc)})
                mark_step("net_slow_guest", t0)

            t0 = time.monotonic()
            for c in clients:
                st = state_by_name[c.name]
                try:
                    st["seen_players"] = b.count_visible_players(c)
                except Exception as exc:
                    st["visibility_error"] = str(exc)
                mem = b.sample_memory(c)
                if mem is None:
                    extra_faults.append({"kind": "memory_read_failed", "player": c.name, "detail": f"could not read memory of {c.name}"})
                else:
                    mem_samples[c.name] = {"start": mem, "peak_rss_mb": mem.get("rss_mb", 0.0)}
            mark_step("check_visible_and_mem", t0)

            for nm in fill_disk_players or []:
                c = _resolve_player(clients, nm)
                if c.small_disk is None:
                    extra_faults.append({"kind": "disk_not_full", "player": c.name, "detail": f"{c.name} has no mounted small disk"})
                else:
                    c.small_disk.fill(leave_bytes=0)
                    disk_report[c.name] = {"mounted": True, **c.small_disk.verify_full()}
                    state_by_name[c.name]["full_disk_expected"] = True
                    state_by_name[c.name]["full_disk_ever_filled"] = True

            t_win0 = time.monotonic()
            th_before = [b.sample_threads(c) for c in clients]

            if eff_cut > 0 and not any(a.get("action") == "cut" for a in actions):
                actions = [{"action": "cut", "seconds": eff_cut, "player": slow_guest_name if single_guest else None}, *actions]

            for idx, act in enumerate(actions):
                check_timeout(f"script:{act['action']}")
                t0 = time.monotonic()
                kind = act["action"]
                if kind == "wait":
                    _sleep_until(act.get("seconds", 1.0), deadline, "script:wait")
                elif kind == "walk":
                    dirs = [(790, 290), (700, 120), (400, 40), (100, 120), (10, 290), (100, 470), (400, 500), (700, 470)]
                    dur = act.get("seconds", 2.0)
                    for i, c in enumerate(clients):
                        if c.alive():
                            x, y = dirs[i % len(dirs)]
                            b.say(c, [f"+0 down {x} {y}", f"+{int(dur * 1000)} up {x} {y}"])
                    _sleep_until(dur + 0.3, deadline, "script:walk")
                elif kind == "cut":
                    secs = act.get("seconds", 5.0)
                    if time.monotonic() + secs > deadline:
                        raise TimeoutError(f"Run time limit ({timeout}s) exceeded during script:cut")
                    restored = net.cut_guest(secs, addr=_resolve_player(clients, act["player"]).addr) if act.get("player") else net.cut(secs)
                    if restored is not None:
                        net_report["restored_after_cut"] = restored
                elif kind == "kill":
                    tgt = _resolve_player(clients, act.get("player", "first_guest"))
                    tgt.meta["expected_dead"] = True
                    b.kill(tgt)
                elif kind == "rejoin":
                    tgt = _resolve_player(clients, act.get("player", "first_guest"))
                    b.restart_and_join(tgt)
                elif kind == "freeze":
                    b.freeze(_resolve_player(clients, act.get("player", "first_guest")))
                elif kind == "thaw":
                    b.thaw(_resolve_player(clients, act.get("player", "first_guest")))
                elif kind == "shot":
                    tgt = _resolve_player(clients, act.get("player", "host"))
                    b.shot(tgt, cfg.out_dir / f"{tgt.name}_step{idx}.png")
                elif kind == "say":
                    tgt = _resolve_player(clients, act.get("player", "host"))
                    b.say(tgt, act["text"])
                elif kind == "fill_disk":
                    tgt = _resolve_player(clients, act.get("player", "first_full_disk"))
                    if tgt.small_disk is None:
                        extra_faults.append({"kind": "disk_not_full", "player": tgt.name, "detail": "no small disk mounted"})
                    else:
                        tgt.small_disk.fill(leave_bytes=0)
                        disk_report[tgt.name] = {"mounted": True, **tgt.small_disk.stats()}
                        state_by_name[tgt.name]["full_disk_expected"] = True
                        state_by_name[tgt.name]["full_disk_ever_filled"] = True
                elif kind == "free_disk":
                    tgt = _resolve_player(clients, act.get("player", "first_full_disk"))
                    if tgt.small_disk is not None:
                        tgt.small_disk.free_space()
                        disk_report[tgt.name] = {"mounted": True, **tgt.small_disk.stats()}
                        state_by_name[tgt.name]["full_disk_expected"] = False
                elif kind == "verify_full":
                    tgt = _resolve_player(clients, act.get("player", "first_full_disk"))
                    try:
                        if tgt.small_disk is None:
                            raise disk.DiskError("no small disk mounted")
                        disk_report[tgt.name] = {"mounted": True, **tgt.small_disk.verify_full()}
                    except disk.DiskError as exc:
                        extra_faults.append({"kind": "disk_not_full", "player": tgt.name, "detail": str(exc)})
                mark_step(f"script:{kind}", t0)

            # A.5 & 15: Make one known belt->inventory change per player in parallel (warming symbols once).
            if verify_world_change:
                t0 = time.monotonic()
                eligible = [
                    c for c in clients
                    if c.alive()
                    and not state_by_name[c.name]["full_disk_expected"]
                    and not state_by_name[c.name]["kill_requested"]
                    and not state_by_name[c.name]["visibility_error"]
                ]
                if eligible:
                    import hands
                    hands.symbols(os.path.realpath(b.config.binary))
                    with concurrent.futures.ThreadPoolExecutor(max_workers=len(eligible)) as ex:
                        futs = {ex.submit(_make_known_world_change, b, c): c for c in eligible}
                        for fut, c in futs.items():
                            try:
                                state_by_name[c.name]["expected_change"] = fut.result()
                            except Exception as exc:
                                extra_faults.append({"kind": "world_change_failed", "player": c.name, "detail": str(exc)})
                mark_step("world_change", t0)

            win_s = max(0.05, time.monotonic() - t_win0)
            th_after = [b.sample_threads(c) for c in clients]
            host_threads_ms = {
                k: round((v - th_before[0].get(k, 0.0)) / win_s * 1000.0, 2)
                for k, v in th_after[0].items()
                if v - th_before[0].get(k, 0.0) > 0.001
            }
            server_ms_s = sum(v for k, v in host_threads_ms.items() if "diablo2" not in k.lower()) or max(host_threads_ms.values(), default=0.0)
            window_metrics = {
                "window_s": round(win_s, 2),
                "host_threads_ms_per_s": host_threads_ms,
                "estimated_step_ms": round(server_ms_s / 25.0, 3),
            }

            for c in clients:
                if c.alive():
                    mem = b.sample_memory(c)
                    if mem:
                        entry = mem_samples.setdefault(c.name, {})
                        entry["end"] = mem
                        entry["peak_rss_mb"] = max(entry.get("peak_rss_mb", 0.0), mem.get("rss_mb", 0.0))

            t0 = time.monotonic()
            guests = [c for c in clients if c.role == "guest"]
            hosts = [c for c in clients if c.role == "host"]
            leave_info: dict[str, dict] = {}
            if guests:
                leave_info.update(b.leave_parallel(guests, timeout=min(30.0, max(5.0, deadline - time.monotonic()))))
            if hosts:
                leave_info.update(b.leave_parallel(hosts, timeout=min(30.0, max(5.0, deadline - time.monotonic()))))
            mark_step("leave_all", t0)

            for c in clients:
                st = state_by_name[c.name]
                li = leave_info.get(c.name, {})
                st["exit_code"] = li.get("exit_code", c.proc.returncode if c.proc else None)
                st["save_modified"] = li.get("save_modified", False)
                st["left_properly"] = li.get("left_properly", False)
                st["save_attempt_seen"] = li.get("save_attempt_seen", False)
                if st["full_disk_expected"] and c.small_disk is not None:
                    try:
                        disk_report[c.name] = {"mounted": True, **c.small_disk.verify_full()}
                        st["full_disk_still_full"] = True
                    except disk.DiskError:
                        st["full_disk_still_full"] = False
                if st["kill_requested"]:
                    kdir = kill_root / c.name
                    ks = kill_moments.parse_spec(st["kill_requested"])
                    struck = None
                    try:
                        struck = kill_moments.read_kill_log(kdir, pid=c.pid) if kdir.is_dir() else None
                    except kill_moments.KillMomentError as exc:
                        extra_faults.append({"kind": "wrong_moment", "player": c.name, "detail": str(exc)})
                    st["kill_struck_entry"] = (struck.kind, struck.kind_index, struck.detail) if struck else None
                    # Verify kind, per-kind number, AND moment name (non-empty, plus exact match if requested).
                    exp_nm = st.get("kill_expected_name")
                    name_ok = bool(struck and struck.detail and (exp_nm is None or struck.detail == exp_nm))
                    st["kill_struck"] = bool(struck and struck.kind == ks.kind and struck.kind_index == ks.index and name_ok)
                    if st["kill_struck"] and exp_nm is None:
                        not_proven.append({"kind": "kill_name_not_compared", "player": c.name, "detail": f"struck {struck.detail!r}; give --kill {c.name}:{st['kill_requested']}@NAME from the counting run"})
                    st["kill_built_without_points"] = (struck is None) and st["exit_code"] == 0
        except Exception as exc:
            run_aborted = True
            now_t = time.monotonic()
            for c in b.clients.values():
                st = state_by_name[c.name]
                st["save_path"] = c.save_path
                if c.meta.get("start_save"):
                    st["start_save"] = c.meta["start_save"]
                if c.proc is not None:
                    rc = c.proc.poll()
                    st["exit_code"] = rc
                    if rc is not None:
                        st["died_at"] = c.meta.get("died_at", now_t)
            fault_player = getattr(exc, "player", None)
            kind = "limit_exceeded" if isinstance(exc, TimeoutError) else "run_error"
            extra_faults.append({"kind": kind, "player": fault_player, "detail": str(exc)})
        finally:
            if net._ACTIVE_SHAPING is not None:
                try:
                    net.reset()
                except Exception:
                    pass
            if tables is not None:
                eval_res = evaluate_run(
                    list(state_by_name.values()),
                    tables,
                    allow_moved=allow_moved,
                    extra_faults=extra_faults,
                    not_proven=not_proven,
                    run_aborted=run_aborted,
                )
            else:
                eval_res = {
                    "ok": False,
                    "status": "failed",
                    "joined": {"expected": len(specs), "actual": 0, "players": [], "ok": False},
                    "verdicts": {},
                    "saves": {},
                    "items": {"status": "not_checked"},
                    "faults": extra_faults,
                    "not_proven": not_proven,
                }

    if clean_dirs:
        for sp in specs:
            bench.safe_remove_bench_dir(cfg.out_dir, cfg.out_dir / sp["name"])

    assert eval_res is not None
    result = {
        "ok": eval_res["ok"],
        "status": eval_res["status"],
        "game": game,
        "mod": str(cfg.mod_dir) if cfg.mod_dir else None,
        "duration_s": round(time.monotonic() - t_start, 2),
        "players": [
            {
                "name": p["name"],
                "role": p["role"],
                "addr": p["addr"],
                "joined": p["joined"],
                "left_properly": p["left_properly"],
                "seen_players": p["seen_players"],
                "exit_code": p["exit_code"],
                "full_disk": p["full_disk"],
            }
            for p in state_by_name.values()
        ],
        "joined": eval_res["joined"],
        "verdicts": eval_res["verdicts"],
        "saves": eval_res["saves"],
        "items": eval_res["items"],
        "memory": mem_samples,
        "step_times": {"phases": step_times, "host": window_metrics},
        "network": net_report,
        "disk": disk_report,
        "faults": eval_res["faults"],
        "not_proven": eval_res["not_proven"],
    }
    out_file.parent.mkdir(parents=True, exist_ok=True)
    out_file.write_text(json.dumps(result, indent=2), encoding="utf-8")
    return result


def _main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="One command to run N Wi-Fi bench players and write one result.json.")
    bench.add_common_args(parser)
    parser.add_argument("-n", "--players", type=int, default=2, choices=range(1, 9), help="Number of players (1..8)")
    parser.add_argument("--roles", help="Comma-separated roles matching -n (default: host,guest,...)")
    parser.add_argument("--player", action="append", help="Explicit player spec host|guest:Name[:save=P][:addr=IP][:disk=64K][:kill=SPEC]")
    parser.add_argument("--game", choices=("d2", "median"), default="d2", help="Game variant")
    parser.add_argument("--mod", help="Optional custom mod MPQ directory")
    parser.add_argument("--net", dest="net_preset", choices=sorted(net.PRESETS.keys()), default="clean", help="Network preset")
    parser.add_argument("--delay-ms", type=float, default=0.0, help="Override netem delay in ms")
    parser.add_argument("--jitter-ms", type=float, default=0.0, help="Override netem jitter in ms")
    parser.add_argument("--loss-pct", type=float, default=0.0, help="Override netem packet loss %%")
    parser.add_argument("--slow-guest", help="Target one guest by name for delay/loss/cut")
    parser.add_argument("--cut-sec", type=float, default=0.0, help="Network cut duration in seconds")
    parser.add_argument("--full-disk", action="append", help="Mount small tmpfs for a player's folders: Player:Size (e.g. Joinb:64K)")
    parser.add_argument("--fill-disk", action="append", help="Fill that player's mounted small disk to ENOSPC after join")
    parser.add_argument("--kill", action="append", help="Pass D2_WIFI_KILL to a player: Player:Spec[@NAME], NAME as the counting run logged it; without it the run is not_proven")
    parser.add_argument("--script", default="join_leave", help=f"Built-in ({', '.join(BUILTIN_SCRIPTS)}) or script file path")
    parser.add_argument("--allow-moved", action="store_true", help="Do not treat moved items as faults (e.g. trade scripts)")
    parser.add_argument("--no-world-change", action="store_true", help="Skip automatic belt->inventory world change (marks run not_proven)")
    parser.add_argument("--timeout", type=float, default=180.0, help="Wall-clock time limit for the entire run in seconds")
    parser.add_argument("--clean", action="store_true", help="Remove marker-bearing per-player folders after writing result.json")
    parser.add_argument("--result", help="Path for the single result JSON file (default: <out>/result.json)")
    args = parser.parse_args(argv)

    need_games = () if args.mod else (args.game,)
    try:
        cfg = bench.BenchConfig.from_args(args, need_games=need_games)
        if args.mod:
            cfg.mod_dir = pathlib.Path(args.mod).resolve()
            if not cfg.mod_dir.is_dir():
                raise bench.BenchSkipped(["--mod directory"])
        specs = _parse_player_specs(args, cfg.saves_dir)
        _validate_net_options(args.net_preset, args.delay_ms, args.jitter_ms, args.loss_pct, args.cut_sec, args.slow_guest)
    except bench.BenchSkipped as exc:
        print(exc)
        return bench.SKIP_EXIT_CODE
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    need_mount = any(s.get("disk_bytes") is not None for s in specs)
    bench.ensure_loopback_netns([__file__, *argv], mount=need_mount)
    res_path = pathlib.Path(args.result).resolve() if args.result else (cfg.out_dir / "result.json")
    try:
        res = execute_run(
            cfg,
            specs,
            game=args.game,
            net_preset=args.net_preset,
            delay_ms=args.delay_ms,
            jitter_ms=args.jitter_ms,
            loss_pct=args.loss_pct,
            slow_guest_name=args.slow_guest,
            cut_sec=args.cut_sec,
            script=args.script,
            fill_disk_players=args.fill_disk,
            clean_dirs=args.clean,
            result_path=res_path,
            allow_moved=args.allow_moved,
            verify_world_change=not args.no_world_change,
            timeout=args.timeout,
        )
    except bench.OutLockError as exc:
        # Never touch the locked folder's result.json when refused by the lock (9).
        print(f"error: {exc}", file=sys.stderr)
        return 1
    except Exception as exc:
        err = {"ok": False, "status": "failed", "faults": [{"kind": "startup_error", "player": None, "detail": str(exc)}]}
        res_path.parent.mkdir(parents=True, exist_ok=True)
        res_path.write_text(json.dumps(err, indent=2), encoding="utf-8")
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
