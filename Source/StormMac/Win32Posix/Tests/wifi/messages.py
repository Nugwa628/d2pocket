#!/usr/bin/env python3
"""Makes the table of messages from recordings: which number, in which state, how often, how long; and what the source can send besides."""

import argparse
from collections import defaultdict
from dataclasses import dataclass, field
import json
import pathlib
import re
import sys

import relay
import wire

WINDOWS = (1, 10)
KINDS = (0x3F, 0x4F, 0x5D, 0x5E)  # numbers whose next byte says what they do
NO_RATES = ("join_broken",)  # slowed down on purpose
HOOK = "PadTestCall.cpp"  # sends only when a test asks it to


class SourceError(RuntimeError):
    """A place in the source that sends a number this script can't read."""


def busiest(times: list[float], width: float, weights: list[int] | None = None) -> int:
    """Most that falls into any window of this width, its end left out. Times in order."""
    weights = weights or [1] * len(times)
    best = held = start = 0
    for t, w in zip(times, weights):
        held += w
        while times[start] <= t - width:
            held -= weights[start]
            start += 1
        best = max(best, held)
    return best


@dataclass
class Seen:
    count: int = 0
    in_steps: int = 0
    sizes: set[int] = field(default_factory=set)
    scenes: set[str] = field(default_factory=set)
    peak: dict[int, int] = field(default_factory=lambda: dict.fromkeys(WINDOWS, 0))

    def add(self, scene: str, own: list, steps: list, rates: bool) -> None:
        self.count += len(own)
        self.in_steps += len(steps)
        self.sizes |= {len(m.data) for m in own + steps}
        self.scenes.add(scene)
        self.count += len(steps)
        if rates:
            for w in WINDOWS:
                self.peak[w] = max(self.peak[w], busiest([m.t for m in own], w))


class Table:
    def __init__(self):
        self.seen: dict[tuple[str, int, str], Seen] = defaultdict(Seen)
        self.kinds: dict[tuple[int, int], Seen] = defaultdict(Seen)
        self.totals: dict[tuple[str, str, str, int], int] = {}

    def add(self, scene: str, conn: relay.Connection, steps=(), rates: bool = True) -> None:
        """steps: (start, end) of the host's test steps; what it sends then is counted, but gives no rate."""
        groups = defaultdict(lambda: ([], []))
        totals = defaultdict(list)
        for m in conn.messages:
            staged = m.way == "C" and any(a <= m.t <= b for a, b in steps)
            keys = [(self.seen, (m.way, m.data[0], m.state))]
            if m.way == "C" and m.data[0] in KINDS:
                keys.append((self.kinds, (m.data[0], m.data[1])))
            for table, key in keys:
                groups[id(table), key][staged].append(m)
            if not staged:
                totals[m.way, m.state].append(m)
        for table in (self.seen, self.kinds):
            for (which, key), (own, in_steps) in groups.items():
                if which == id(table):
                    table[key].add(scene, own, in_steps, rates)
        if rates:
            for (way, state), sent in totals.items():
                times = [m.t for m in sent]
                for w in WINDOWS:
                    for what, weights in (("messages", None), ("bytes", [len(m.data) for m in sent])):
                        key = (way, state, what, w)
                        self.totals[key] = max(self.totals.get(key, 0), busiest(times, w, weights))


# Calls whose number is no constant, by file, function and first argument: what it can be.
_VARIABLE = {
    # ClickWithSkillOnUnitOrCoord. 0x0B and 0x12 are in its switch, but its only caller ExecuteSkillAction halts on them.
    ("UnitMode.cpp", "D2GSSendShortShort", "(uint8_t)eModeAction"): (1, 3, 5, 8, 0xC, 0xF),
    ("UnitMode.cpp", "D2GSSendIntInt", "(uint8_t)eModeAction"): (2, 4, 6, 7, 9, 0xA, 0xD, 0xE, 0x10, 0x11),
    ("npcmenu.cpp", "D2GSSendIntIntIntInt", "byTransactionCmd"): (0x33, 0x35),
}
_NAMED = {
    "SendCreateGame": (0x67,),
    "SendGameLogon": (0x68,),
    "SendLeaveGame": (0x69,),
    "SendUnknown1": (0x6A,),
    "SendEnterGameEnvironment": (0x6B,),
    "SendSaveFile": (0x6C,),
    "SendPing": (0x6D,),
    "SendWardenResponse": (0x66,),
    "SendPlayerRelation": (0x5D,),
    "SendPartyAction": (0x5E,),
    "D2GSSendChat": (0x14, 0x15),
}
_CALL = re.compile(r"\b(?:Msg::)?(" + "|".join(_NAMED) + r"|D2GSSend(?:Cmd|(?:Short|Int)+))\s*\(\s*((?:\(\w+\))?[^,()]*)")


def calls(text: str, path: str) -> list[tuple[int, str]]:
    """(number, file:line) of every message this file sends."""
    out = []
    for m in _CALL.finditer(text):
        where = f"{path}:{text.count(chr(10), 0, m.start()) + 1}"
        name, arg = m[1], m[2].strip()
        if name in _NAMED:
            numbers = _NAMED[name]
        elif re.fullmatch(r"'.'", arg):
            numbers = (ord(arg[1]),)
        elif re.fullmatch(r"0[xX][0-9a-fA-F]+|\d+", arg):
            numbers = (int(arg, 0),)
        elif (key := (pathlib.PurePath(path).name, name, arg)) in _VARIABLE:
            numbers = _VARIABLE[key]
        else:
            raise SourceError(f"{where}: {name}({arg}, ...): which number?")
        out += [(n, where) for n in numbers]
    return out


def places() -> dict[int, list[str]]:
    """Every number the client's source sends, with its places. Msg.cpp only holds the functions they call."""
    out: dict[int, list[str]] = defaultdict(list)
    root = wire.SOURCE / "D2Client"
    for path in sorted(root.rglob("*.cpp")):
        if path.name == HOOK:
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        name = str(path.relative_to(root))
        if path.name == "Msg.cpp":
            continue
        for number, where in calls(text, name):
            out[number].append(where)
    return dict(out)


def _span(values: set[int]) -> str:
    return str(min(values)) if len(values) == 1 else f"{min(values)} to {max(values)}"


def _rows(head: list[str], rows: list[list]) -> list[str]:
    return ["| " + " | ".join(head) + " |", "|" + "---|" * len(head), *("| " + " | ".join(map(str, r)) + " |" for r in rows), ""]


def _seen_rows(table: Table, way: str) -> list[str]:
    head = ["Number", "State", "Seen", "of it in test steps", "Size", "Most in 1 s", "Most in 10 s", "Scenes"]
    rows = []
    for (w, number, state), s in sorted(table.seen.items(), key=lambda x: (x[0][1], relay.STATES.index(x[0][2]))):
        if w == way:
            scenes = sorted(s.scenes)
            named = ", ".join(scenes) if len(scenes) <= 4 else f"{len(scenes)} scenes"
            rows.append([f"0x{number:02X}", state, s.count, s.in_steps or "", _span(s.sizes), s.peak[1], s.peak[10], named])
    if way == "S":
        head.pop(3)
        for r in rows:
            r.pop(3)
    return _rows(head, rows)


def report(table: Table, scenes: list[str], notes: str) -> str:
    sent = {n for way, n, _ in table.seen if way == "C"}
    can = places()
    out = ["# Messages between client and server, as recorded", "", notes.strip(), ""] if notes else ["# Messages between client and server, as recorded", ""]
    out += ["## How to read it", "",
            "- Rates are the busiest window of one connection, over all recordings. A window is measured where it is fullest, not on whole seconds.",
            "- States follow the client's own messages: admitted, after 0x67 or 0x68 joining, after 0x6B playing, after 0x69 leaving.",
            "- \"In test steps\": sent while the host's test hook moved it. Counted as seen, left out of the rates.",
            f"- Left out of the rates altogether, because the server was slowed down: {', '.join(NO_RATES)}.",
            f"- Recordings: {', '.join(scenes)}.", "",
            "## Client to server, recorded", "", *_seen_rows(table, "C"),
            "## Kinds inside a number (the second byte)", "",
            *_rows(["Number", "Kind", "Seen", "Most in 1 s", "Most in 10 s"],
                   [[f"0x{n:02X}", f"0x{k:02X}", s.count, s.peak[1], s.peak[10]] for (n, k), s in sorted(table.kinds.items())]),
            "## Everything one connection sent together", ""]
    keys = sorted({k[:2] for k in table.totals}, key=lambda k: (k[0], relay.STATES.index(k[1])))
    out += _rows(["Way", "State", "Messages in 1 s", "in 10 s", "Bytes in 1 s", "in 10 s"],
                 [[{"C": "client to server", "S": "server to client"}[way], state,
                   *(table.totals[way, state, what, w] for what in ("messages", "bytes") for w in WINDOWS)] for way, state in keys])
    out += ["## The client can send it, no recording has it", "",
            *_rows(["Number", "Size", "Places in Source/D2Client"],
                   [[f"0x{n:02X}", wire.OUTGOING[n] if wire.OUTGOING[n] > 0 else "variable", ", ".join(can[n])] for n in sorted(set(can) - sent)]),
            "## It has a size in the table, but no place in the client sends it", "",
            ", ".join(f"0x{n:02X}" for n, size in enumerate(wire.OUTGOING) if size and n not in can and n not in sent) or "None.", "",
            "## Where the recorded ones are sent", "",
            *_rows(["Number", "Places in Source/D2Client"], [[f"0x{n:02X}", ", ".join(can.get(n, ["none found"]))] for n in sorted(sent)]),
            "## Server to client, recorded", "", *_seen_rows(table, "S"),
            "## Server to client, has a size in the table, no recording has it", "",
            ", ".join(f"0x{n:02X}" for n, size in enumerate(wire.INCOMING) if size and not any(("S", n, st) in table.seen for st in relay.STATES)), ""]
    return "\n".join(out)


def load(table: Table, folder: pathlib.Path) -> None:
    """One scene's folder as scenes.py leaves it: <game>/<scene>/wire.jsonl and steps.json."""
    scene = folder.name
    path = folder / "wire.jsonl"
    with path.open(encoding="ascii") as f:
        began = json.loads(f.readline())["unix"]
    steps = json.loads((folder / "steps.json").read_text())
    if steps.keys() - {"Hosta"} and any(steps[k] for k in steps if k != "Hosta"):
        raise ValueError(f"{folder}: test steps on a guest")
    host_steps = [(a - began, b - began) for a, b in steps["Hosta"]]
    for conn in relay.read_recording(path, allow_cut=scene == "join_broken"):
        table.add(f"{folder.parent.name} {scene}", conn, host_steps if conn.role == "host" else (), scene not in NO_RATES)


def _main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folders", nargs="+", type=pathlib.Path, help="scene folders, <game>/<scene>")
    ap.add_argument("--notes", type=pathlib.Path, help="text to put first")
    ap.add_argument("--out", type=pathlib.Path, required=True)
    args = ap.parse_args(argv)
    table = Table()
    for folder in args.folders:
        load(table, folder)
    args.out.write_text(report(table, [f"{f.parent.name} {f.name}" for f in args.folders], args.notes.read_text() if args.notes else ""))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
