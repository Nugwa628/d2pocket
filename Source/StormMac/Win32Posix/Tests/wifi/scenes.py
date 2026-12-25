#!/usr/bin/env python3
"""Scenes that are recorded: each plays one kind of play with a host and a guest, both games."""

import argparse
import dataclasses
import json
import pathlib
import subprocess
import sys
import time

import bench
import hands
import relay
from hands import ITEM, MONSTER, OBJECT, PLAYER, SLOTS, STEP_ENV, Hands, SceneError

ACT1 = {"akara": 148, "gheed": 147, "charsi": 154, "kashya": 150, "warriv": 155}
STASH, PORTAL = 267, 59
WAYPOINTS = {119, 145, 156, 157, 237, 238, 288, 323, 324, 398, 402, 429, 494, 496, 511, 539}
KIT = {
    "d2": {"sword": "crs", "helm": "cap", "belt": "hbl", "shield": "buc", "throw": "jav"},
    "median": {"sword": "104", "helm": "615", "belt": "629", "shield": "621", "throw": "148"},
}
FIREBALL, TELEPORT = 47, 54


def prepare(config: bench.BenchConfig, game: str, kind: str) -> pathlib.Path:
    """Makes a character with the game's own test steps: "strong", with a kit of items, or "weak", who can die."""
    kit, texts = KIT[game], ["waypoints all"]
    if kind == "strong":
        give = [
            "ibk", "tbk", "box", "r01", "gcv 2", "isc 2", "hp1 2", f"{kit['sword']} sockets", kit["helm"], kit["belt"],
            f"{kit['shield']} worn", f"{kit['throw']} stash", "yps stash",
        ]
        texts += ["hero 40", "gold 200000", "points 20 10", f"skill {FIREBALL} 5", f"skill {TELEPORT} 5", f"hotkey 1 {FIREBALL}", f"hotkey 2 {TELEPORT}", f"hotkey 3 {FIREBALL}", *(f"give {g}" for g in give)]
    with bench.Bench(dataclasses.replace(config, out_dir=config.out_dir / f"make-{kind}", record=False)) as b:
        h = Hands(b, b.start("Maker", game=game, env=STEP_ENV))
        if h.items("box", "inventory") and "give box" in texts:
            texts.remove("give box")
        for text in texts:
            h.step(text)
        if kind == "strong":
            h.step("item rin 0 2 unid")
            h.wait("the ring on the ground", lambda: [u for u in h.units(ITEM) if u.mode == 3])
            h.touch(h.units(ITEM)[0])
            h.wait("the ring", lambda: h.items("rin", "inventory"))
        b.leave(h.client)
        made = config.out_dir / f"{kind}.d2s"
        made.write_bytes(h.client.save_path.read_bytes())
    return made


# Pieces that several scenes use

TO_WAYPOINT = [(5644, 5904), (5639, 5896), (5634, 5889)]  # from where a new game starts, seed 12345
CHARACTER, PARTY, INVENTORY = ("stats", "c"), ("party", "p"), ("inventory", "i")
GOLD, STASH_GOLD, TRADE_OK, TRADE_NO = (492, 462), (163, 93), (319, 462), (371, 462)
OWN_LINE, INVITE, LOOT, SQUELCH, HOSTILE, LEAVE_PARTY = (184, 86), (297, 142), (356, 142), (376, 142), (104, 148), (332, 87)


def talk(h: Hands, npc: str) -> None:
    """Gets that NPC's menu; the first words of a new one are skipped."""
    for _ in range(6):
        try:
            h.touch(h.units(MONSTER, ACT1[npc])[0], pause=0.8)
        except SceneError:  # walks on
            continue
        for _ in range(3):
            if h.lines():
                return
            h.key("Escape", pause=0.6)
            if "esc" in h.open_panels():
                h.key("Escape")
                break
    raise SceneError(f"{h.name}: no menu from {npc}")


def amount(h: Hands, number: int) -> None:
    h.do(f"0 type {number}")
    h.key("Return", pause=0.5)


def meet(a: Hands, g: Hands) -> None:
    x, y = g.tile()
    a.step(f"goto {x + 3} {y + 3}", may_fail=True)


def travel(h: Hands, tab: int, line: int) -> None:
    """From the waypoint one stands at to another act's or area's."""
    h.still()
    x, y = h.tile()
    for last in (False, True):  # as a player would, who clicks again when nothing comes; twice nothing is a fault
        h.touch(next(u for u in h.units(OBJECT) if u.cls in WAYPOINTS), pause=0.8)
        try:
            h.wait("waypoint panel", lambda: "waypoint" in h.open_panels(), 5.0)
            break
        except TimeoutError:
            if last:
                raise
            print(f"{h.name}: the first click on the waypoint opened nothing", flush=True)
    h.click((116, 178, 238, 300, 360)[tab], 77)
    h.click(112, 138 + 35 * line)
    h.wait("another place", lambda: max(abs(h.tile()[0] - x), abs(h.tile()[1] - y)) > 20, 15.0)
    h.do("0 move 400 100", pause=0.5)


# The scenes


def items(a: Hands, g: Hands) -> None:
    """Belt, body, both hands, sockets, books, scrolls, stacks, ground, stash, gold and cube."""
    kit = KIT[g.client.game]
    g.panel(*INVENTORY)
    # identify with the book, then wear and take off
    book, ring = g.item("ibk"), g.item("rin")
    g.click(*g.cell("inventory", book.col, book.row), right=True)
    g.click(*g.cell("inventory", ring.col, ring.row), pause=0.6)
    for code, slot in ((kit["helm"], "head"), (kit["belt"], "belt"), ("rin", "rring")):
        g.grab(g.item(code))
        g.click(*SLOTS[slot])
        g.empty()
    # swap what is worn with what is on the cursor, and both ways of a hand
    g.grab(g.item(kit["shield"]))
    g.click(*SLOTS["larm"], pause=0.6)
    g.lay("inventory", *free(g, g.items(mode=4)[0]))  # the staff, which takes both hands
    g.key("w", pause=0.8)
    g.key("w", pause=0.8)
    # gems into sockets
    sword = g.item(kit["sword"])
    x, y = g.cell("inventory", sword.col, sword.row)
    for code in ("gcv", "r01"):
        g.grab(g.item(code))
        g.click(x, y, pause=0.6)
    for it in g.items(mode=4):
        g.lay("inventory", *free(g, it))
    # drink from the belt, by key and by click, fill it again, scroll into the book
    g.key("1")
    g.click(468, 577, right=True)
    g.grab(g.item("hp1"))
    g.click(437, 577)
    if g.items(mode=4):
        g.lay("inventory", *free(g, g.items(mode=4)[0]))
    if g.items("hp1", "inventory"):
        potion = g.item("hp1")
        g.click(*g.cell("inventory", potion.col, potion.row), right=True)
    scroll, book = g.item("tsc"), g.item("tbk")
    g.grab(scroll)
    g.click(*g.cell("inventory", book.col, book.row))
    if g.items(mode=4):
        g.lay("inventory", *free(g, g.items(mode=4)[0]))
    # to the ground and back, by hand and gold
    g.grab(g.item("gcv"))
    g.click(150, 330)
    g.empty()
    g.click(*GOLD)
    amount(g, 77)
    g.panel(*INVENTORY, want=False)
    for _ in range(2):
        g.wait("things on the ground", lambda: [u for u in g.units(ITEM) if u.mode == 3])
        g.touch(g.units(ITEM)[0], pause=0.8)
    # stash
    g.touch(g.units(OBJECT, STASH)[0], pause=1.0)
    g.wait("stash", lambda: "stash" in g.open_panels())
    g.grab(g.item("gcv"))
    g.lay("stash", 0, 7)
    g.grab(g.item("gcv", "stash"))
    g.lay("inventory", *free(g, g.items(mode=4)[0]))
    g.click(*GOLD)
    amount(g, 1000)
    g.click(*STASH_GOLD)
    amount(g, 500)
    # cube, open beside the stash
    box = g.item("box")
    g.click(*g.cell("inventory", box.col, box.row), right=True, pause=0.8)
    g.wait("cube", lambda: "cube" in g.open_panels())
    for code in ("gcv", "hp1"):
        if g.items(code, "inventory"):
            g.grab(g.item(code))
            g.lay("cube", *((0, 0) if code == "gcv" else (1, 0)))
    g.click(240, 336, pause=0.8)
    g.shot("cube")


def free(h: Hands, it, grid: str = "inventory") -> tuple[int, int]:
    """A free place for an item on a page."""
    size = {("inventory", "d2"): (10, 4), ("inventory", "median"): (10, 6), ("stash", "d2"): (6, 8), ("stash", "median"): (10, 10)}
    cols, rows = size[grid, h.client.game]
    full = {(i.col + c, i.row + r) for i in h.items(page=grid) for c in range(i.width) for r in range(i.height)}
    for col in range(cols - it.width + 1):
        for row in range(rows - it.height + 1):
            if not any((col + c, row + r) in full for c in range(it.width) for r in range(it.height)):
                return col, row
    raise SceneError(f"{h.name}: no room for {it.code}")


def trade(a: Hands, g: Hands) -> None:
    """Refused, taken back, cancelled in the window, then done with an item each way and gold."""
    meet(a, g)

    def ask():
        for _ in range(6):  # soon after a refusal the server doesn't pass it on
            g.touch(next(u for u in g.units(PLAYER) if u.id != g.me()), pause=1.0)
            if any(t.lower().startswith("ok") for t, _, _ in a.lines()):
                return
            if g.lines():
                g.choose("cancel")
            time.sleep(1)
        raise SceneError("the question to trade never came")

    ask()
    a.choose("cancel")
    ask()
    g.choose("cancel")
    ask()
    a.choose("ok")
    for h in (a, g):
        h.wait("trade window", lambda: h.trade_state() == 3)
    a.click(*TRADE_NO)
    a.calm()
    g.calm()
    ask()
    a.choose("ok")
    for h in (a, g):
        h.wait("trade window", lambda: h.trade_state() == 3)
        h.grab(h.item("tsc" if h is a else "isc"))
        h.lay("mine", 0, 0)
    a.click(*GOLD)
    amount(a, 1234)
    a.click(*TRADE_OK)
    a.click(*TRADE_OK)
    time.sleep(3)  # an offer that has just changed can't be agreed to at once
    a.click(*TRADE_OK)
    g.click(*TRADE_OK, pause=1.0)
    for h in (a, g):
        h.wait("end of the trade", lambda: h.trade_state() == 0)


def party(a: Hands, g: Hands) -> None:
    """Asked, taken back, asked, joined, left; loot, ears, hostile and back."""
    for h in (a, g):
        h.panel(*PARTY)
    a.click(*INVITE, pause=0.8)
    a.click(*INVITE, pause=0.8)
    a.click(*INVITE, pause=0.8)
    g.click(*INVITE, pause=0.8)
    for _ in range(2):
        g.click(*LOOT)
    g.click(*LEAVE_PARTY, pause=0.8)
    for spot in (LOOT, SQUELCH) * 2:
        g.click(*spot)
    g.click(*HOSTILE, pause=1.5)
    g.shot("hostile")
    g.click(*HOSTILE, pause=1.5)


def chat(a: Hands, g: Hands) -> None:
    """To all, to one, a shout, the longest line, and the spoken phrases."""
    for h, other in ((a, g), (g, a)):
        for text in ("hello", f"/w {other.name} only you", "!loud", "/me waves", "x" * 200, "/players", f"/msg {other.name} hi"):
            h.key("Return")
            h.do(f"0 type {text}", pause=0.3)
            h.key("Return")
        for n in range(8):
            h.key(f"Keypad {n}", pause=0.3)


def waypoints(a: Hands, g: Hands) -> None:
    """Act 1 to act 2 to act 5 and back, a town portal, and both clients in different acts."""
    g.follow(TO_WAYPOINT)
    travel(g, 1, 0)
    travel(g, 3, 0)
    a.step("near waypoint")
    travel(a, 0, 1)
    travel(g, 0, 1)
    a.panel(*INVENTORY)
    book = a.item("tbk")
    a.click(*a.cell("inventory", book.col, book.row), right=True, pause=1.5)
    a.panel(*INVENTORY, want=False)
    a.touch(a.units(OBJECT, PORTAL)[0], pause=1.0)


def people(a: Hands, g: Hands) -> None:
    """Charsi and Gheed: buy, sell, repair, imbue, gamble."""
    a.step("near charsi")
    a.step("quest 3 pending")
    talk(a, "charsi")
    a.choose("trade")
    a.wait("shop", lambda: "shop" in a.open_panels())
    x, y = a.cell("shop", 0, 0)
    a.click(x, y, right=True, pause=1.0)  # buys it at once
    worn = a.item(KIT[a.client.game]["shield"])
    a.click(*a.cell("inventory", worn.col, worn.row), pause=0.6)
    if a.items(mode=4):
        a.lay("inventory", worn.col, worn.row)
    sold = a.item("isc")
    a.do("0 keydown Left Ctrl")
    a.click(*a.cell("inventory", sold.col, sold.row), pause=1.0)
    a.do("0 keyup Left Ctrl")
    a.click(367, 462, pause=0.8)  # repairs everything
    a.shot("shop")
    a.calm()
    talk(a, "charsi")
    a.choose("imbue")
    helm = a.item(KIT[a.client.game]["helm"])
    a.grab(helm)
    a.click(164, 150, pause=0.6)
    a.click(137, 243, pause=1.0)
    a.shot("imbue")
    if a.items(mode=4):  # Median doesn't imbue this one
        a.lay("inventory", helm.col, helm.row)
    a.calm()
    a.step("near kashya")  # Gheed is only there once somebody came near
    a.step("near gheed")
    talk(a, "gheed")
    a.choose("gamble", pause=1.0)
    a.click(*a.cell("shop", 0, 0), right=True, pause=1.0)
    a.calm()


def hire(a: Hands, g: Hands) -> None:
    """Akara heals and talks, Kashya hires out; the guest uses the panels that send something."""
    a.step("near akara")
    talk(a, "akara")
    a.choose("talk")
    a.shot("talk")
    a.click(400, 60, pause=1.0)
    a.calm()
    a.step("near kashya")
    a.step("quest 2")
    talk(a, "kashya")
    a.choose("hire")
    a.click(247, 139, pause=1.0)
    a.shot("hire")
    a.calm()
    # the panels that send something, on the guest
    g.panel(*CHARACTER)
    for y in (152, 214, 300, 362):
        g.click(220, y)
    g.panel(*CHARACTER, want=False)
    g.panel("skilltree", "t")
    g.click(*((507, 99) if g.client.game == "d2" else (440, 96)))
    g.panel("skilltree", "t", False)
    g.panel("quests", "q")
    for x in (116, 178):
        g.click(x, 77)
    g.click(320, 467)
    g.panel("quests", "q", False)
    for icon, key in ((693, "F1"), (740, "F2")):
        g.panel("skillselect", "s")
        g.do(f"0 move {icon} 440")
        g.key(key)
        g.key("s")
    for key in ("F1", "F2", "w", "r", "r"):
        g.key(key)


def dead(h: Hands) -> bool:
    return next(u for u in h.units(PLAYER) if u.id == h.me()).mode in (0, 17)


def fight(a: Hands, g: Hands) -> None:
    """Out by the waypoint; the strong host shoots, the weak guest is killed, comes back and takes the body."""
    a.step("near waypoint")
    travel(a, 0, 1)
    x, y = a.tile()
    a.step(f"goto {x + 8} {y}", may_fail=True)  # off the waypoint, where the guest has to click
    g.follow(TO_WAYPOINT)
    travel(g, 0, 1)
    end = time.monotonic() + 60
    while not dead(g):
        if time.monotonic() > end:
            raise SceneError("nothing killed the guest")
        foe = next((u for u in g.units(MONSTER) if u.mode not in (0, 12) and u.cls not in (150, 152)), None)
        if foe is None:
            x, y = g.tile()
            g.click(700, 150, pause=0.8)
            continue
        x, y = g.on_screen(foe.x, foe.y)
        far = max(1.0, abs(x - 400) / 330, abs(y - 285) / 200)
        g.hold(int(400 + (x - 400) / far), int(285 + (y - 305) / far), 900)
    g.shot("dead")
    body = g.tile()
    for _ in range(12):  # not taken until the fall is over
        g.key("Escape", pause=1.0)
        if not dead(g):
            break
    for _ in range(12):  # makes the way to the body free, by hand
        foe = next((u for u in a.units(MONSTER) if u.mode not in (0, 12) and u.cls not in (150, 152)), None)
        if foe is None:
            break
        try:
            a.touch(foe, right=True, pause=0.4)
        except SceneError:
            pass
    a.step(f"goto {body[0] + 2} {body[1] + 2}", may_fail=True)
    a.step("clear", may_fail=True)
    g.follow(TO_WAYPOINT)
    travel(g, 0, 1)
    g.go(*body, near=5, timeout=25.0)
    bodies = lambda: [u for u in g.units(PLAYER) if u.mode in (0, 17)]
    for _ in range(6):
        if not bodies():
            break
        try:
            g.touch(bodies()[0], pause=1.5)
        except SceneError:  # the name of a thing on the ground covers it
            if things := [u for u in g.units(ITEM) if u.mode == 3]:
                g.touch(things[0], pause=1.0)
    g.wait("the body gone", lambda: not bodies())


def fast(a: Hands, g: Hands) -> None:
    """The most a person can send with mouse and keys: held button, mad clicking, every key at once."""
    g.follow(TO_WAYPOINT)
    travel(g, 0, 1)  # no skills in town
    x, y = g.tile()
    g.go(x + 9, y + 2)
    round_ = [(400 + dx, 285 + dy) for dx, dy in ((150, 0), (110, 70), (0, 100), (-110, 70), (-150, 0), (-110, -70), (0, -100), (110, -70))]
    g.do("0 move 550 285", "10 down 550 285", *(f"{100 + 50 * i} move {x} {y}" for i, (x, y) in enumerate(round_ * 20)), "8150 up 550 285")
    g.do("0 key F1", "300 keydown Left Shift", "400 down 500 200", "3400 up 500 200", "3600 keyup Left Shift")
    g.hold(500, 200, 3000, right=True)
    for right in ("", " right"):
        steps = []
        for i in range(150):
            x, y = round_[i % 8]
            steps += [f"{i * 40} down {x} {y}{right}", f"{i * 40 + 20} up {x} {y}{right}"]
        g.do(*steps, pause=0.5)
    g.do(*(f"{i * 30} key {k}" for i, k in enumerate(["r", "w", "r", "F1", "F2", "1", "2"] * 20)), pause=0.5)


def fast_pad(a: Hands, g: Hands) -> None:
    """The same with a pad's stick and buttons, a finger as stick, and an item taken up and laid down."""
    g.follow(TO_WAYPOINT)
    travel(g, 0, 1)  # no skills in town
    x, y = g.tile()
    g.go(x + 9, y + 2)
    turn = [(0.0, -1.0), (0.7, -0.7), (1.0, 0.0), (0.7, 0.7), (0.0, 1.0), (-0.7, 0.7), (-1.0, 0.0), (-0.7, -0.7)]
    steps = []
    for i in range(100):
        x, y = turn[i % 8]
        steps += [f"{i * 100} axis leftx {x}", f"{i * 100} axis lefty {y}"]
    g.do(*steps, "10100 axis leftx 0", "10100 axis lefty 0")
    for button in ("A", "X", "B", "RB"):
        steps = []
        for i in range(25):
            steps += [f"{i * 80} pad {button} down", f"{i * 80 + 40} pad {button} up"]
        g.do(*steps)
        g.do(f"0 pad {button} down", f"2500 pad {button} up")
    g.do("0 pad unplug")
    steps = ["0 finger 1 down 150 420"]
    for i in range(100):
        x, y = turn[i % 8]
        steps.append(f"{100 + i * 100} finger 1 move {int(150 + 70 * x)} {int(420 + 70 * y)}")
    g.do(*steps, "10200 finger 1 up 150 420")
    # items up and down as quickly as the answers come
    g.do("0 move 400 100")
    g.panel(*INVENTORY)
    it = g.item("tsc")
    x, y = g.cell("inventory", it.col, it.row)
    g.do(*(f"{i * 60} click {x} {y}" for i in range(80)), pause=1.0)
    if g.items(mode=4):
        g.lay("inventory", it.col, it.row)


def join(a: Hands, g: Hands) -> None:
    """The guest leaves, joins again, is killed, joins again, closes the window, joins again; then the host leaves first."""
    b = g.bench
    b.leave(g.client)
    b.restart_and_join(g.client)
    b.kill(g.client)
    b.restart_and_join(g.client)
    b.say(g.client, "+0 quit")
    g.client.proc.wait(timeout=20)
    b.restart_and_join(g.client)
    b.leave(a.client)
    time.sleep(3)
    g.shot("alone")
    b.kill(g.client)


def join_broken(a: Hands, g: Hands) -> None:
    """The guest gives up at several moments of joining, by the window and by the key; the line is slow meanwhile."""
    b = g.bench
    b.leave(g.client)
    for n, (after, step) in enumerate(((0.0, "quit"), (0.6, "quit"), (1.5, "quit"), (3.0, "quit"), (0.8, "key Escape"))):
        guest = b.start(f"Quit{'abcde'[n]}", role="guest", game=g.client.game, save=g.client.save_path, wait_ready=False)
        b._wait_cond(lambda: guest.pid in bench.tcp_state(b.port)["client_pids"], 20.0, "the connection", [guest], interval=0.01)
        time.sleep(after)
        b.say(guest, f"+0 {step}")
        try:
            guest.proc.wait(timeout=6)
        except subprocess.TimeoutExpired:
            b.kill(guest)


SCENES = {f.__name__: f for f in (join, join_broken, items, trade, party, chat, waypoints, people, hire, fight, fast, fast_pad)}


class HostHangs(SceneError):
    """Not a finding of the scene: PadTestCall.cpp's ServerPlayer takes two locks in the other order than the server's thread."""


def play(config: bench.BenchConfig, game: str, scene: str, made: dict[str, pathlib.Path]) -> pathlib.Path:
    """One recording: a host and a guest, the scene, both leave. Leaves out_dir/wire.jsonl and out_dir/steps.json."""
    slow = ("--filter", "relay:SlowServer") if scene == "join_broken" else ()
    with bench.Bench(dataclasses.replace(config, record=True, relay_args=slow)) as b:
        a = Hands(b, b.start("Hosta", game=game, save=made["strong"], env=STEP_ENV))
        g = Hands(b, b.start("Joinb", role="guest", game=game, save=made["weak" if scene == "fight" else "strong"]))
        try:
            SCENES[scene](a, g)
            for h in (g, a):
                if h.client.alive():
                    h.calm()
                    b.leave(h.client)
        except Exception as exc:
            if a.client.alive() and a.hangs():
                raise HostHangs(f"{scene}: the host stopped, as its test hook can make it") from exc
            for h in (a, g):
                if h.client.alive():
                    h.shot("failed")
            raise
        (config.out_dir / "steps.json").write_text(json.dumps({h.name: h.awake for h in (a, g)}))
        return b.stop_relay()


def _main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", choices=("d2", "median"))
    parser.add_argument("scene", nargs="+", choices=("characters", *SCENES), help="'characters' comes first, once")
    bench.add_common_args(parser)
    args = parser.parse_args(argv)
    try:
        config = bench.BenchConfig.from_args(args, need_games=(args.game,))
    except bench.BenchSkipped as exc:
        print(exc)
        return bench.SKIP_EXIT_CODE
    bench.ensure_loopback_netns([__file__, *argv])
    folder = config.out_dir / args.game
    made = {kind: folder / f"{kind}.d2s" for kind in ("strong", "weak")}
    for scene in args.scene:
        if scene == "characters":
            for kind in made:
                prepare(dataclasses.replace(config, out_dir=folder), args.game, kind)
            continue
        for left in (2, 1, 0):
            try:
                path = play(dataclasses.replace(config, out_dir=folder / scene), args.game, scene, made)
                break
            except HostHangs as exc:
                print(f"{args.game} {exc}; {left} more tries", flush=True)
                if not left:
                    raise
        found = relay.read_recording(path)
        print(f"{args.game} {scene}: {sum(len(c.messages) for c in found)} messages on {len(found)} connections")
    return 0


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
