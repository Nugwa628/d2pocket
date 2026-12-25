#!/usr/bin/env python3
"""Plays one bench client: mouse, keys and test steps of the game, and what the client shows at the moment."""

import json
import os
import re
import struct
import subprocess
import time
from typing import NamedTuple

import bench

UI = {
    "inventory": 1, "stats": 2, "skillselect": 3, "skilltree": 4, "chat": 5, "npcmenu": 8, "esc": 9, "shop": 12,
    "anvil": 14, "quests": 15, "waypoint": 20, "party": 22, "trade": 23, "log": 24, "stash": 25, "cube": 26, "merc": 36,
}
GRIDS = {
    "inventory": "pInventoryGridScreenCoordinated", "stash": "pBigBankPageGridScreenCoordinates",
    "cube": "pTransmogrifyBoxGridScreenCoordinates",
    "shop": "pNpcInventoryGridScreenCoordinates", "mine": "pTradePage2GridScreenCoordinates",
    "theirs": "pTradePage1GridScreenCoordinates",
}
SLOTS = {
    "head": (562, 90), "neck": (618, 106), "torso": (562, 178), "rarm": (447, 165), "larm": (672, 165), "gloves": (446, 250),
    "rring": (506, 251), "belt": (562, 251), "lring": (618, 251), "feet": (678, 250),
}
PAGES = {"inventory": 0, "trade": 1, "trade2": 2, "cube": 3, "stash": 4}
PLAYER, MONSTER, OBJECT, MISSILE, ITEM, WARP = range(6)
_LEFT = {"stats", "quests", "party", "waypoint", "trade", "stash", "cube", "shop", "merc"}
_RIGHT = {"inventory", "skilltree", "trade", "stash", "cube", "shop"}
_CELL, _CELLS = 40, 3000
_HOOK = "D2Client::Input::PadTestCall()::s_szTest"
STEP_ENV = {"D2_PAD_TEST": "", "BENCH_STEPS": ("wait 3".ljust(_CELL - 1) + ",") * _CELLS}
_symbols: dict[str, dict[str, int]] = {}


class Unit(NamedTuple):
    kind: int
    cls: int
    id: int
    mode: int
    x: int
    y: int


class Item(NamedTuple):
    """mode: 0 on a page, 1 worn, 2 in the belt, 4 on the cursor."""

    code: str
    id: int
    mode: int
    page: int
    col: int
    row: int
    width: int
    height: int


class SceneError(bench.BenchError):
    """The game didn't do what the scene needs."""


def symbols(binary: str) -> dict[str, int]:
    if binary not in _symbols:
        out = subprocess.run(["nm", "-C", binary], capture_output=True, text=True, check=True).stdout
        _symbols[binary] = {ln[19:]: int(ln[:16], 16) for ln in out.splitlines() if ln[17:18] in "bBdD"}
    return _symbols[binary]


class Hands:
    """Host clients started with STEP_ENV also take the game's own test steps (Input/PadTestCall.cpp)."""

    def __init__(self, b: bench.Bench, client: bench.Client):
        self.bench, self.client, self.name = b, client, client.name
        self._binary = os.path.realpath(client.meta.get("binary", b.config.binary))
        self._base = next(
            int(ln.split("-")[0], 16) for ln in open(f"/proc/{client.pid}/maps") if ln.rstrip().endswith(self._binary)
        )
        self.awake: list[tuple[float, float]] = []  # when test steps ran, in seconds of time.time()
        self._cells = self._cell = 0

    # What the client shows

    def mem(self, addr: int, size: int) -> bytes:
        with open(f"/proc/{self.client.pid}/mem", "rb") as fp:
            fp.seek(addr)
            return fp.read(size)

    def sym(self, name: str) -> int:
        return self._base + symbols(self._binary)[name]

    def _ptr(self, addr: int) -> int:
        return struct.unpack("<Q", self.mem(addr, 8))[0]

    def open_panels(self) -> set[str]:
        flags = struct.unpack("<38i", self.mem(self.sym("D2Client::UI::Draw::GFX_bShowUIFlag"), 152))
        return {name for name, i in UI.items() if flags[i]}

    def cell(self, grid: str, col: int, row: int) -> tuple[int, int]:
        """Middle of a cell on the screen."""
        cols, rows, left, _, top, _, w, h = struct.unpack("<BB2xiiiiBB", self.mem(self.sym("D2Client::UI::Inv::" + GRIDS[grid]), 22))
        if col >= cols or row >= rows:
            raise SceneError(f"{grid} has {cols}x{rows} cells")
        return left + w * col + w // 2, top + h * row + h // 2

    def spot(self) -> tuple[int, int]:
        """Where the player stands, in world pixels."""
        unit = self._ptr(self.sym("D2Client::UNIT::CUnit::pPlayerUnit"))
        return struct.unpack("<ii", self.mem(self._ptr(unit + 0x38) + 8, 8))

    def me(self) -> int:
        return struct.unpack("<I", self.mem(self._ptr(self.sym("D2Client::UNIT::CUnit::pPlayerUnit")) + 16, 4))[0]

    def tile(self) -> tuple[int, int]:
        unit = self._ptr(self.sym("D2Client::UNIT::CUnit::pPlayerUnit"))
        _, x, _, y = struct.unpack("<4H", self.mem(self._ptr(unit + 0x38), 8))
        return x, y

    def on_screen(self, x: int, y: int) -> tuple[int, int]:
        """World pixels to this screen, where a unit has its feet; an open panel moves the view aside."""
        open_, (u, v) = self.open_panels(), self.spot()
        return 400 + x - u + 200 * bool(open_ & _LEFT) - 200 * bool(open_ & _RIGHT), 285 + y - v

    def see(self, other: "Hands") -> tuple[int, int]:
        """Where another player has the feet on this screen."""
        return self.on_screen(*other.spot())

    def units(self, kind: int, cls: int | None = None) -> list[Unit]:
        """What this client knows around it, nearest first."""
        table, found = self.sym("D2Client::UNIT::CUnit::ServerSideUnitHashTables") + kind * 1024, []
        for at in struct.unpack("<128Q", self.mem(table, 1024)):
            while at:
                raw = self.mem(at, 336)
                c, i, mode, path = *struct.unpack_from("<i8xIi", raw, 4), struct.unpack_from("<Q", raw, 56)[0]
                if path and (cls is None or c == cls):
                    found.append(Unit(kind, c, i, mode, *struct.unpack("<ii", self.mem(path + 8, 8))))
                at = struct.unpack_from("<Q", raw, 320)[0]
        x, y = self.spot()
        return sorted(found, key=lambda u: abs(u.x - x) + 2 * abs(u.y - y))

    def items(self, code: str | None = None, page: str | None = None, mode: int | None = None) -> list[Item]:
        """What this character carries."""
        inv = self._ptr(self._ptr(self.sym("D2Client::UNIT::CUnit::pPlayerUnit")) + 132)
        at, held, found = self._ptr(inv + 24), self._ptr(inv + 56), []
        chain = [held] if held else []
        while at:
            chain.append(at)
            at = self._ptr(self._ptr(at + 24) + 108)
        for at in chain:
            raw = self.mem(at, 64)
            c, i, m, data, path = *struct.unpack_from("<i8xIi", raw, 4), *struct.unpack_from("<Q", raw, 24), *struct.unpack_from("<Q", raw, 56)
            txt = self.mem(self._ptr(self.sym("gsItemsTable") + 8) + c * 424, 424)
            col, row = struct.unpack("<ii", self.mem(path + 16, 8)) if path else (-1, -1)
            it = Item(txt[128:132].decode("latin-1").strip(), i, m, self.mem(data + 69, 1)[0], col, row, txt[271], txt[272])
            if (code is None or it.code == code) and (page is None or (it.mode, it.page) == (0, PAGES[page])) and (mode is None or m == mode):
                found.append(it)
        return found

    def item(self, code: str, page: str | None = "inventory", mode: int | None = None) -> Item:
        found = self.items(code, page, mode)
        if not found:
            raise SceneError(f"{self.name} has no {code!r} in {page}")
        return found[0]

    def lines(self) -> list[tuple[str, int, int]]:
        """The lines to click in the open dialogs, each with its place."""
        at, out = self._ptr(self.sym("D2Client::UI::Dialog::gpDialogActual")), []
        while at:
            raw, down = self.mem(at, 2892), 0
            left, top, width = struct.unpack_from("<iii", raw, 48)
            for i in range(struct.unpack_from("<i", raw, 84)[0]):
                line = raw[116 + 276 * i:][:276]
                y, clicks = struct.unpack_from("<i", line, 240)[0], struct.unpack_from("<i", line, 272)[0]
                if clicks == 1:
                    out.append((line[:240].decode("utf-16-le").split("\0")[0], left + width // 2, top + y + down - 4))
                down += y
            at = struct.unpack_from("<Q", raw, 2884)[0]
        return out

    def choose(self, *starts: str, pause: float = 0.5) -> None:
        """Clicks the line that begins with one of these words."""
        def find():
            return next(((x, y) for word in starts for text, x, y in self.lines() if text.lower().startswith(word)), None)
        self.click(*self.wait(f"line {starts}", find, 5.0), pause=pause)

    def trade_state(self) -> int:
        return struct.unpack("<i", self.mem(self.sym("D2Client::UI::Trade::g_nTradeWindowState"), 4))[0]

    def wait(self, what: str, cond, timeout: float = 10.0):
        return self.bench._wait_cond(cond, timeout, f"{what} on {self.name}", [self.client])

    # Mouse and keys

    def do(self, *steps: str, pause: float = 0.0) -> None:
        """Script steps, each with the milliseconds from now; returns when the last is due, plus pause."""
        self.bench.say(self.client, ["+" + s for s in steps])
        time.sleep(max(int(s.split()[0]) for s in steps) / 1000 + 0.25 + pause)

    def click(self, x: int, y: int, right: bool = False, pause: float = 0.3) -> None:
        side = " right" if right else ""
        self.do(f"0 move {x} {y}", f"60 down {x} {y}{side}", f"140 up {x} {y}{side}", pause=pause)

    def hold(self, x: int, y: int, ms: int, right: bool = False) -> None:
        side = " right" if right else ""
        self.do(f"0 move {x} {y}", f"50 down {x} {y}{side}", f"{50 + ms} up {x} {y}{side}")

    def key(self, name: str, pause: float = 0.3) -> None:
        self.do(f"0 key {name}", pause=pause)

    def aim(self, unit: Unit) -> tuple[int, int]:
        """Moves the pointer until the game marks that unit."""
        flat = ((0, 0), (0, -8), (0, 8), (10, 0), (-10, 0)) if unit.kind == ITEM else ()
        for dx, dy in (*flat, (0, -30), (0, -15), (0, -50), (12, -25), (-12, -25), (0, 0), (25, -35), (-25, -35), (0, -70), (40, -10), (-40, -10)):
            now = next((u for u in self.units(unit.kind) if u.id == unit.id), None)
            if not now:
                raise SceneError(f"{self.name} no longer sees {unit}")
            x, y = self.on_screen(now.x, now.y)
            self.do(f"0 move {x + dx} {y + dy}")
            has, kind, guid = (struct.unpack("<i", self.mem(self.sym("D2Client::_Selection::" + n), 4))[0] for n in ("bHasSelectedUnit", "eSelectedUnitType", "nSelectedUnitGUID"))
            if has and (kind, guid) == (unit.kind, unit.id):
                return x + dx, y + dy
        raise SceneError(f"{self.name} can't point at {unit} around {x},{y}")

    def touch(self, unit: Unit, right: bool = False, pause: float = 0.3) -> None:
        self.click(*self.aim(unit), right=right, pause=pause)

    def go(self, x: int, y: int, near: int = 3, timeout: float = 8.0) -> None:
        """Walks to a tile that is on the screen."""
        end = time.monotonic() + timeout
        while True:
            u, v = self.tile()
            if max(abs(x - u), abs(y - v)) <= near:
                return
            if time.monotonic() > end:
                raise SceneError(f"{self.name} stands at {u},{v}, not at {x},{y}")
            dx, dy = (x - u - y + v) * 16, (x - u + y - v) * 8
            far = max(1.0, abs(dx) / 330, abs(dy) / 200)
            self.click(int(400 + dx / far), int(285 + dy / far), pause=0.5)

    def still(self) -> None:
        """Waits until the player stands: on the run the picture moves on under the pointer, and a click misses what it was aimed at."""
        was = None
        while was != (was := self.spot()):
            time.sleep(0.25)

    def follow(self, points: list[tuple[int, int]]) -> None:
        for x, y in points:
            self.go(x, y)

    def grab(self, it: Item) -> None:
        """Takes an item off a page onto the cursor."""
        grid = next(n for n, p in PAGES.items() if p == it.page)
        x, y = self.cell({"trade": "mine"}.get(grid, grid), it.col, it.row)
        self.click(x, y)
        self.wait(f"{it.code} on the cursor", lambda: self.items(it.code, mode=4))

    def lay(self, grid: str, col: int, row: int) -> None:
        """Puts what is on the cursor into a page, its upper left cell there."""
        it = self.items(mode=4)[0]
        (x, y), (u, v) = self.cell(grid, col, row), self.cell(grid, col + it.width - 1, row + it.height - 1)
        self.click((x + u) // 2, (y + v) // 2)
        self.empty()

    def empty(self) -> None:
        self.wait("empty cursor", lambda: not self.items(mode=4))

    def panel(self, name: str, key: str, want: bool = True) -> None:
        if (name in self.open_panels()) != want:
            self.key(key)
            self.wait(f"{name} {'open' if want else 'closed'}", lambda: (name in self.open_panels()) == want)

    def hangs(self) -> bool:
        """No frame for five seconds."""
        try:
            self.bench.shot(self.client, self.client.run_dir / "_hangs.bmp", timeout=5.0, as_png=False)
        except TimeoutError:
            return True
        return False

    def calm(self) -> None:
        """Closes speech, menus and panels."""
        for _ in range(8):
            before = self.open_panels()
            self.key("Escape")
            if before == {"esc"} and not self.open_panels():
                return
        raise SceneError(f"{self.name}: still open: {self.open_panels()}")

    def shot(self, name: str):
        return self.bench.shot(self.client, self.bench.config.out_dir / f"{self.name}-{name}.png")

    # The game's own test steps, on the host only

    def _wake(self, on: bool) -> None:
        """Awake, the hook locks the game twice in every frame, which can lock up a host for good: only awake during a step."""
        with open(f"/proc/{self.client.pid}/mem", "r+b", 0) as fp:
            fp.seek(self.sym(_HOOK))
            fp.write(struct.pack("<Q", self._cells if on else 0))

    def _find_cells(self) -> None:
        fields = open(f"/proc/{self.client.pid}/stat").read().rsplit(")", 1)[1].split()
        start, end = int(fields[47]), int(fields[48])
        at = self.mem(start, end - start).find(b"\0BENCH_STEPS=")
        if at < 0:
            raise SceneError(f"{self.name} was not started with STEP_ENV")
        self._cells = start + at + len(b"\0BENCH_STEPS=")

    def step(self, text: str, timeout: float = 12.0, may_fail: bool = False) -> bool:
        """Runs one test step now: the list in the client's memory is waiting steps, and one ahead is replaced."""
        if not self._cells:
            self._find_cells()
        if len(text) >= _CELL or "," in text:
            raise ValueError(f"step too long: {text!r}")
        log = self.client.read_log()
        at = max(len(re.findall(r"^PadTest \[.*\] tick .*: starts$", log, re.M)) + 1, self._cell + 1)
        if at >= _CELLS:
            raise SceneError("no test steps left")
        self._cell = at
        off = self.client.log_size()
        with open(f"/proc/{self.client.pid}/mem", "r+b", 0) as fp:
            fp.seek(self._cells + at * _CELL)
            fp.write(text.ljust(_CELL - 1).encode())
        rx = re.compile(r"^PadTest \[" + re.escape(text) + r" *\] tick .*: (PASS|FAIL|not possible here|no such step.*)$", re.M)
        since = time.time()
        self._wake(True)
        try:
            result = self.wait(f"test step {text!r}", lambda: rx.search(self.client.read_log(off)), timeout)[1]
        finally:
            self._wake(False)
            self.awake.append((since, time.time()))
        if result != "PASS" and not may_fail:
            raise SceneError(f"{self.name}: test step {text!r}: {result}")
        return result == "PASS"
