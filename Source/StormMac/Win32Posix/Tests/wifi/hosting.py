#!/usr/bin/env python3
"""A hosted Wi-Fi game with the real gate, screens and saves: clients on 127.0.0.1 in a network of their own."""

import argparse
import dataclasses
import functools
import pathlib
import re
import struct
import subprocess
import sys
import time

from PIL import Image, ImageStat

import bench
import items
from hands import ITEM, OBJECT, PLAYER, Hands

SPLASH, MULTI, NEXT, FIRST_GAME, OPEN_TO_ALL = (465, 120), (400, 355), (640, 557), (300, 116), (620, 260)
BRING_STASH = (412, 380)
ADDRESS, CANCEL = (240, 548, 420, 566), (345, 417, 455, 429)
LET_IN, STRIP_GROUND, STRIP_BUTTON = (505, 42), (90, 100, 420, 138), (450, 30, 700, 52)
OPEN_IS_ON = (490, 245, 518, 278)
BOXES = "D2Client::UI::WifiBoxes::(anonymous namespace)::"
AT_TITLE = r"Client thread close #\d+[\s\S]*Disconnect from BNET"
INVENTORY, TRADE_OK = ("inventory", "i"), (319, 462)
STASH, SHARED_TAB, SHARED_PAGE = 267, {"d2": (176, 76), "median": (148, 76)}, 5
SETTINGS = (
    "[HKEY_CURRENT_USER\\Software\\Blizzard Entertainment\\Diablo II]\n"
    "Wi-Fi Test Told=dword:00000001\nWi-Fi Notifications Asked=dword:00000001\n"
)


def listeners() -> str:
    """What this network listens on, the gate's own port aside."""
    found = subprocess.run(["ss", "-tlnH"], capture_output=True, text=True, check=True).stdout.splitlines()
    return "\n".join(line for line in found if ":41140 " not in line)


def brightness(picture: pathlib.Path, box: tuple[int, int, int, int]) -> float:
    with Image.open(picture) as im:
        return ImageStat.Stat(im.convert("L").crop(box)).mean[0]


@functools.lru_cache
def _places(binary: str) -> tuple[int, dict[str, int]]:
    """Where the boxes in the game keep the buttons they have drawn, and the number of each button."""
    out = subprocess.run(
        ["gdb", "-nx", "-batch", "-iex", "set debuginfod enabled off", "-ex", f"p (long)&'{BOXES}s'.aPlaces - (long)&'{BOXES}s'", "-ex", f"ptype '{BOXES}Act'", binary],
        capture_output=True, text=True, timeout=90,
    ).stdout  # fmt: skip
    at, acts = re.search(r"^\$1 = (\d+)$", out, re.M), re.search(r"\{([^}]*)\}", out)
    if not at or not acts:
        raise bench.BenchError(f"the boxes look different in memory: {out[-300:]}")
    return int(at[1]), {a.strip().split("::")[-1]: n for n, a in enumerate(acts[1].split(","))}


def button(b: bench.Bench, client: bench.Client, act: str) -> tuple[int, int] | None:
    """The middle of a box's button that is on the screen now, by its name in WifiBoxes.cpp."""
    binary = str(client.meta.get("binary", b.config.binary))
    (offset, acts), h = _places(binary), Hands(b, client)
    at = h.sym(BOXES + "s") + offset
    for _ in range(5):  # they are listed anew in every frame
        try:
            first, last = struct.unpack("<QQ", h.mem(at, 16))
            places = list(struct.iter_unpack("<6i", h.mem(first, last - first))) if 0 < last - first <= 24 * 40 else []
        except (OSError, struct.error):
            places = []
        for left, top, right, bottom, is_act, _ in places:
            if is_act == acts[act]:
                return (left + right) // 2, (top + bottom) // 2
        time.sleep(0.01)
    return None


class WifiBench(bench.Bench):
    """The bench's clients, but they meet over the Wi-Fi screens. No PIN: the host lets each guest in."""

    def _prepare_client(self, name: str, **more) -> bench.Client:
        client = super()._prepare_client(name, **{**more, "env": {"D2_WIFI_LOOPBACK": "1", "D2_PHONE_MENU": "1", **(more.get("env") or {})}})
        (client.save_path.parents[1] / "Registry.ini").write_text(SETTINGS, encoding="ascii")
        return client

    def _still(self, client: bench.Client, path: pathlib.Path) -> pathlib.Path:
        """A picture once the screen has come to rest: a screen takes no click while it fades in."""
        last = self.shot(client, path.with_name("_last.bmp"), as_png=False)
        for _ in range(20):
            time.sleep(0.15)
            now = self.shot(client, path, as_png=False)
            if bench.image_diff_ratio(last, now) < 0.02:
                break
            now.replace(last)
        return path

    def _screen(self, client: bench.Client, step: str, at: tuple[int, int], timeout: float = 20.0) -> None:
        """One click that leads to another screen; each picture is kept for whoever looks for a fault."""
        before = self._still(client, client.run_dir / f"{step}.bmp")
        deadline = time.monotonic() + timeout
        while True:
            try:
                self._click_and_wait_change(client, *at, before, timeout=2.0)
                return
            except TimeoutError:
                if time.monotonic() > deadline:
                    raise

    def _from_list(self, client: bench.Client, step: str, at: tuple[int, int]) -> None:
        """Out of the list of games: it takes no click while it loads, and only it has a button in the middle."""
        while brightness(self._still(client, client.run_dir / f"{step}.bmp"), ADDRESS) > 30:
            try:
                self._screen(client, step, at, timeout=0.0)
            except TimeoutError:
                pass

    def _drive_to_game(self, client: bench.Client, timeout: float = 60.0) -> None:
        self.wait_log(client, r"SDLEnsureDevice: Renderer", timeout=20.0)
        self.wait_log(client, r"d2intro640x292\.bik|script .* steps", timeout=20.0)
        off = client.log_size()
        self.say(client, "+50 click {} {}".format(*SPLASH))
        self.wait_log(client, r"Disconnect from BNET", timeout=15.0, start_offset=off)
        self._screen(client, "1-title", MULTI)
        if client.role == "host":
            self._from_list(client, "2-games", NEXT)
            while brightness(self._still(client, client.run_dir / "_open.bmp"), OPEN_IS_ON) < 35:  # the characters may still be read
                self.say(client, "+50 click {} {}".format(*OPEN_TO_ALL))
            self._screen(client, "3-host", NEXT)
            return
        self._from_list(client, "3-list", FIRST_GAME)
        asking = client.run_dir / "_asking.bmp"  # the host's phone for a newer save
        self._wait_cond(lambda: brightness(self._still(client, asking), CANCEL) < 45, 30.0, "the characters", [client])
        if client.meta.get("stash", True):
            self.say(client, "+50 click {} {}".format(*BRING_STASH))
        self._screen(client, "4-characters", NEXT)
        self.let_in(next(c for c in self.clients.values() if c.role == "host"))

    def let_in(self, host: bench.Client, timeout: float = 20.0) -> None:
        """Waits for the strip that asks, and says yes."""
        probe = host.run_dir / "_strip.bmp"

        def asked() -> bool:
            self.shot(host, probe, as_png=False)
            return brightness(probe, STRIP_GROUND) < 20 and brightness(probe, STRIP_BUTTON) > 45

        self._wait_cond(asked, timeout, "a guest who asks", [host], interval=0.2)
        while asked():  # it takes no click in the moment it comes up
            self.say(host, "+50 click {} {}".format(*LET_IN))
            time.sleep(0.4)

    def answer(self, client: bench.Client, act: str, off: int, timeout: float = 30.0) -> None:
        """Presses a box's button until the client is back at the title. Not before it is there: a click into the world drops what is held."""
        deadline, seen = time.monotonic() + timeout, False
        while not re.search(AT_TITLE, client.read_log(off)):
            if time.monotonic() > deadline:
                raise TimeoutError(f"{client.name} stays in the game" if seen else f"no box on {client.name}")
            if at := button(self, client, act):
                seen = True
                self.say(client, "+0 click {} {}".format(*at))
            time.sleep(0.5 if at else 0.1)

    def quit(self, client: bench.Client) -> None:
        client.meta["expected_dead"] = True
        self.say(client, "+50 quit")
        client.proc.wait(timeout=15.0)
        if client.proc.returncode != 0:
            raise bench.BenchError(f"{client.name} ended with code {client.proc.returncode}")

    def leave(self, client: bench.Client, timeout: float = 30.0, for_everyone: bool = False) -> None:
        """Through the game's own menu, whatever is open; the title comes once everything is saved."""
        off = client.log_size()
        probe = client.run_dir / "_menu.bmp"
        for _ in range(8):
            self.say(client, "+0 key Escape")
            time.sleep(0.6)
            if bench.is_esc_menu_image(self.shot(client, probe, as_png=False)):
                break
        else:
            raise TimeoutError(f"no menu on {client.name}")
        self.say(client, "+50 click {} {}".format(*bench.ESC_SAVE_EXIT_XY))
        if for_everyone:
            self.answer(client, "EndForAll", off, timeout)
        self._past_left_box(client, off, timeout)
        self.quit(client)

    def _past_left_box(self, client: bench.Client, off: int, timeout: float) -> None:
        """After a slow save a guest is shown "You have left the game". While it still saves, the button there is "Don't wait": not that one."""
        deadline = time.monotonic() + timeout
        while not re.search(AT_TITLE, client.read_log(off)):
            if time.monotonic() > deadline:
                raise TimeoutError(f"{client.name} stays in the game")
            time.sleep(0.2)
            if client.role == "guest" and (at := button(self, client, "TitleMenu")):
                self.say(client, "+0 click {} {}".format(*at))

    def wait_connected(self, target, timeout: float = 45.0) -> dict:
        self.wait_ingame_parallel([target] if isinstance(target, bench.Client) else list(target), timeout=timeout)
        return {}


def start(b: WifiBench, config: bench.BenchConfig, game: str) -> tuple[Hands, Hands]:
    """A host and a guest in one game, with nothing of the old network play open."""
    saves = bench.pick_saves(config.saves_dir, game, 2)
    host = Hands(b, b.start("Hosta", game=game, save=saves[0], timeout=30.0))
    if listeners():
        raise bench.BenchError(f"a hosted game listens: {listeners()}")
    guest = Hands(b, b.start("Joinb", role="guest", game=game, save=saves[1], timeout=30.0))
    for one, other in ((host, guest), (guest, host)):
        one.wait(f"{other.name} in sight", lambda: any(u.id == other.me() for u in one.units(PLAYER)), 20.0)
        one.shot("both")
    return host, guest


def give(a: Hands, b: Hands, code: str = "tsc") -> int:
    """Over the ground: b has the item afterwards, and it is on no other page."""
    a.panel(*INVENTORY)
    item = a.item(code)
    a.grab(item)
    a.click(150, 330)
    a.empty()
    a.panel(*INVENTORY, want=False)
    b.panel(*INVENTORY, want=False)  # still open after a trade: what is picked up would stay on the pointer, and the next click drops it
    b.wait("the item on the ground", lambda: [u for u in b.units(ITEM) if u.mode == 3])
    had = len(b.items(code))
    b.touch(next(u for u in b.units(ITEM) if u.mode == 3), pause=0.8)
    b.wait(f"{code} picked up", lambda: len(b.items(code)) > had or not [u for u in b.units(ITEM) if u.mode == 3])
    return item.id


def ask_to_trade(a: Hands, b: Hands) -> None:
    for _ in range(6):
        a.touch(next(u for u in a.units(PLAYER) if u.id == b.me()), pause=1.0)
        if any(text.lower().startswith("ok") for text, _, _ in b.lines()):
            b.choose("ok")
            for h in (a, b):
                h.wait("trade window", lambda: h.trade_state() == 3)
            return
        time.sleep(1)
    raise bench.BenchError("the question to trade never came")


def small(h: Hands) -> str:
    """Something of theirs to hand over, whatever this game gives a new character."""
    return next(i.code for i in h.items(page="inventory") if i.code != "box" and i.width == 1)


def offer(h: Hands, code: str) -> None:
    h.grab(h.item(code))
    h.lay("mine", 0, 0)


# What two players do before somebody goes. Each returns how many items change hands.


def nothing(host: Hands, guest: Hands) -> int:
    return 0


def handed(host: Hands, guest: Hands) -> int:
    give(host, guest)
    return 1


def traded(host: Hands, guest: Hands) -> int:
    ask_to_trade(guest, host)
    offer(host, "tbk")
    offer(guest, small(guest))
    time.sleep(3)  # an offer that has just changed can't be agreed to at once
    host.click(*TRADE_OK)
    guest.click(*TRADE_OK, pause=1.0)
    for h in (host, guest):
        h.wait("end of the trade", lambda: h.trade_state() == 0)
    return 2


def held(host: Hands, guest: Hands) -> int:
    for h, code in ((host, "tbk"), (guest, small(guest))):
        h.panel(*INVENTORY)
        h.grab(h.item(code))
    return 0


def offered(host: Hands, guest: Hands) -> int:
    ask_to_trade(guest, host)
    offer(host, "tbk")
    offer(guest, small(guest))
    return 0


BEFORE = {f.__name__: f for f in (nothing, handed, traded, held, offered)}


# How they go. Each ends with both programs ended and nothing kept for anybody.


def leaves(b: WifiBench, host: Hands, guest: Hands) -> None:
    b.leave(guest.client)
    b.wait_ingame(host.client)
    b.leave(host.client)


def host_ends(b: WifiBench, host: Hands, guest: Hands) -> None:
    off = guest.client.log_size()
    b.leave(host.client, for_everyone=True)
    b.answer(guest.client, "TitleMenu", off)
    b.quit(guest.client)


def guest_killed(b: WifiBench, host: Hands, guest: Hands) -> None:
    """Its last save is on the host's phone alone; it gets it when it comes back."""
    guest.client.meta["expected_dead"] = True
    b.kill(guest.client)
    host.wait("the guest gone", lambda: not any(u.id != host.me() for u in host.units(PLAYER)), 40.0)
    b.restart_and_join(guest.client)
    b.leave(guest.client)
    b.leave(host.client)


def host_killed(b: WifiBench, host: Hands, guest: Hands) -> None:
    """Both have the state of one and the same frame, whichever that was."""
    off = guest.client.log_size()
    host.client.meta["expected_dead"] = True
    b.kill(host.client)
    b.answer(guest.client, "TitleMenu", off, timeout=45.0)
    b.quit(guest.client)
    b.restart_and_join(host.client)
    b.restart_and_join(guest.client)
    b.leave(guest.client)
    b.leave(host.client)


def host_killed_late(b: WifiBench, host: Hands, guest: Hands) -> None:
    """Straight after the guest has left with its last save: the same frame has the host's, whose own file may be older."""
    b.leave(guest.client)
    host.client.meta["expected_dead"] = True
    b.kill(host.client)
    b.restart_and_join(host.client)
    b.leave(host.client)


def gate(h: Hands, call: str) -> None:
    """What the app calls when it goes to the background and comes back; there is no background here."""
    space = "_ZN10Win32Posix4Wifi"
    line = f"call ((void (*)(void*)) {space}4Host{len(call)}{call}Ev)(((void* (*)()) {space}7TheHostEv)())"
    done = subprocess.run(["gdb", "-p", str(h.client.pid), "-batch", "-ex", line], capture_output=True, text=True, timeout=40)
    if done.returncode or "No symbol" in done.stderr:
        raise bench.BenchError(f"{call} was not called: {done.stderr[-300:]}")


def stands(h: Hands) -> bool:
    return h.mem(h.sym("D2Game::GAME::Server::gbWifiStands"), 1) == b"\1"


def goes_on(b: WifiBench, host: Hands, guest: Hands) -> None:
    """The host's app is away for a moment and comes back."""
    gate(host, "Pause")
    host.wait("the world stands", lambda: stands(host))
    guest.shot("away")
    gate(host, "Resume")
    host.wait("the world goes on", lambda: not stands(host))
    time.sleep(1)
    leaves(b, host, guest)


def guest_killed_away(b: WifiBench, host: Hands, guest: Hands) -> None:
    """The guest is lost while the world stands: its last frame is taken all the same."""
    gate(host, "Pause")
    host.wait("the world stands", lambda: stands(host))
    guest.client.meta["expected_dead"] = True
    b.kill(guest.client)
    time.sleep(1)
    gate(host, "Resume")
    host.wait("the world goes on", lambda: not stands(host))
    host.wait("the guest gone", lambda: not any(u.id != host.me() for u in host.units(PLAYER)), 40.0)
    b.restart_and_join(guest.client)
    leaves(b, host, guest)


HOW = {f.__name__: f for f in (goes_on, guest_killed_away, host_killed_late, leaves, host_ends, guest_killed, host_killed)}


def in_stash(client: bench.Client, tables: items.GameTables) -> list[items.ParsedItem]:
    """What lies on the shared pages at home, in the layout of StashFile::Build."""
    path, found, at = client.save_path.parent / "SharedStash-Softcore.d2pstash", [], 60
    data = path.read_bytes() if path.exists() else bytes(70)
    for _ in range(5):
        count, at = int.from_bytes(data[at : at + 2], "little"), at + 2
        for _ in range(count):
            size, start = int.from_bytes(data[at : at + 2], "little"), at + 10
            at = start + size
            found += items._parse_item_list(b"JM\1\0" + data[start:at], 0, tables, 96, "player")[0]
    return found


def compare(clients: tuple[bench.Client, ...], tables: items.GameTables) -> dict:
    """Every item counted before and after, in the characters and stashes of all; none had anything in the stash before."""
    after = {c.name: items.read_d2s(c.save_path, tables) for c in clients}
    for c in clients:
        after[c.name].items += in_stash(c, tables)
    return items.compare_players({c.name: items.parse_d2s(c.meta["start_save"], tables) for c in clients}, after)


def shared_page(h: Hands, game: str) -> None:
    h.touch(h.units(OBJECT, STASH)[0], pause=1.0)
    h.wait("the stash", lambda: "stash" in h.open_panels(), 15.0)
    h.click(*SHARED_TAB[game], pause=1.0)
    h.shot("shared")


def shared(h: Hands) -> list:
    return [i for i in h.items(mode=0) if i.page == SHARED_PAGE]


def run_stashes(config: bench.BenchConfig, game: str) -> str:
    """Both leave two items on a shared page, come back with those stashes, and take one item out again."""
    tables = items.GameTables.from_data_dir(config.data_dir_for(game))
    with WifiBench(config) as b:
        both = start(b, config, game)
        clients = tuple(h.client for h in both)
        taken = []
        for h in both:
            shared_page(h, game)
            for i, item in enumerate([i for i in h.items(page="inventory") if i.width == 1 and i.code != "box"][:2]):
                h.grab(item)
                h.lay("stash", 2 * i, 0)
            h.wait("two on the page", lambda h=h: len(shared(h)) == 2)
        for h in reversed(both):
            b.leave(h.client)
        lay = {c.name: len(in_stash(c, tables)) for c in clients}
        if set(lay.values()) != {2} or not (diff := compare(clients, tables))["ok"] or diff["moved"]:
            raise bench.BenchError(f"after the first time {lay} items lie there: {diff}")
        for c in clients:
            b.restart_and_join(c)
        for h in (Hands(b, c) for c in clients):
            shared_page(h, game)
            h.wait("both items again", lambda h=h: len(shared(h)) == 2)
            item = shared(h)[0]
            had = len(h.items(item.code, "inventory"))
            free = next((c, r) for r in range(4) for c in range(10) if all(not (i.col <= c < i.col + i.width and i.row < r + item.height and r < i.row + i.height) for i in h.items(page="inventory")))
            h.click(*h.cell("stash", item.col, item.row))
            h.wait(f"{item.code} on the cursor", lambda h=h: h.items(item.code, mode=4))
            h.lay("inventory", *free)
            h.wait("one left", lambda h=h: len(shared(h)) == 1 and len(h.items(item.code, "inventory")) == had + 1)
            taken.append(item.code)
        for c in reversed(clients):
            b.leave(c)
    lay = {c.name: len(in_stash(c, tables)) for c in clients}
    diff = compare(clients, tables)
    if set(lay.values()) != {1} or not diff["ok"] or diff["moved"]:
        raise bench.BenchError(f"{lay} items lie there: {bench.serialize_item_diff(diff)}")
    return f"every item once, {' and '.join(taken)} out of the stashes again"


def run_start(config: bench.BenchConfig, game: str) -> str:
    with WifiBench(config) as b:
        start(b, config, game)
    return "both play"


def run_play(config: bench.BenchConfig, game: str, before: str, how: str) -> str:
    """Every item counted before and after, in the files of both."""
    tables = items.GameTables.from_data_dir(config.data_dir_for(game))
    with WifiBench(config) as b:
        host, guest = start(b, config, game)
        try:
            change_hands = BEFORE[before](host, guest)
            HOW[how](b, host, guest)
        except Exception:
            for h in (host, guest):
                if h.client.alive():
                    h.shot("failed")
            raise
    diff = compare((host.client, guest.client), tables)
    moved = sum(m["count"] for m in diff["moved"])
    if not diff["ok"] or moved not in ((0, change_hands) if how == "host_killed" else (change_hands,)):
        raise bench.BenchError(f"{moved} items changed hands, not {change_hands}: {bench.serialize_item_diff(diff)}")
    return f"every item once, {moved} changed hands"


SCENES = {"start": run_start, "stashes": run_stashes}
for _before in BEFORE:
    for _how in HOW:
        SCENES[f"{_before}-{_how}"] = lambda config, game, before=_before, how=_how: run_play(config, game, before, how)


def _main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", choices=("d2", "median"))
    parser.add_argument("scene", nargs="+", choices=SCENES)
    bench.add_common_args(parser)
    args = parser.parse_args(argv)
    try:
        config = bench.BenchConfig.from_args(args, need_games=(args.game,))
    except bench.BenchSkipped as exc:
        print(exc)
        return bench.SKIP_EXIT_CODE
    bench.ensure_loopback_netns([__file__, *argv])
    for scene in args.scene:
        folder: pathlib.Path = config.out_dir / args.game / scene
        print(f"{args.game} {scene}: {SCENES[scene](dataclasses.replace(config, out_dir=folder), args.game)}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
