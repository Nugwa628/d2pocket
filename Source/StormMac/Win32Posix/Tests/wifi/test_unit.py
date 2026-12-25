#!/usr/bin/env python3
"""Unit tests for items.py and net.py (no game files or root required)."""

import argparse
from collections import Counter
import os
import pathlib
import struct
import tempfile
import unittest
from unittest import mock

from PIL import Image

import bench
import items
import net


class BitWriter:
    """Minimal LSB-first bit writer for building synthetic .d2s test fixtures."""

    def __init__(self):
        self._buf = bytearray()
        self._cur = 0
        self._bits = 0

    def write(self, val: int, count: int):
        for i in range(count):
            if (val >> i) & 1:
                self._cur |= 1 << self._bits
            self._bits += 1
            if self._bits == 8:
                self._buf.append(self._cur)
                self._cur = 0
                self._bits = 0

    def finish(self) -> bytes:
        if self._bits:
            self._buf.append(self._cur)
            self._cur = 0
            self._bits = 0
        return bytes(self._buf)


def _make_synthetic_tables() -> items.GameTables:
    # Build minimal binary tables matching D2ItemStatCostTxt (0x144), D2ItemsTxt (0x1A8), D2ItemTypesTxt (0xE4).
    n_stats = 360
    stat_buf = bytearray(4 + n_stats * 0x144)
    struct.pack_into("<I", stat_buf, 0, n_stats)

    def set_stat(sid, csvbits=0, csvparam=0, savebits0=0, saveadd0=0, saveparam0=0):
        base = 4 + sid * 0x144
        struct.pack_into("<H", stat_buf, base + 0x00, sid)
        stat_buf[base + 0x0A] = csvbits
        stat_buf[base + 0x0B] = csvparam
        stat_buf[base + 0x19] = savebits0
        struct.pack_into("<i", stat_buf, base + 0x1C, saveadd0)
        struct.pack_into("<i", stat_buf, base + 0x24, saveparam0)

    set_stat(0, csvbits=10, savebits0=7, saveadd0=32)  # strength
    set_stat(12, csvbits=7)  # level
    set_stat(14, csvbits=25)  # gold
    set_stat(31, savebits0=11, saveadd0=10)  # armorclass
    set_stat(72, savebits0=8, saveadd0=0)  # durability
    set_stat(73, savebits0=8, saveadd0=0)  # maxdurability
    set_stat(204, savebits0=16, saveparam0=16)  # item_charged_skill
    set_stat(194, savebits0=4, saveadd0=0)  # item_numsockets
    set_stat(356, savebits0=2, saveadd0=0)  # questitemdifficulty

    n_types = 60
    type_buf = bytearray(4 + n_types * 0xE4)
    struct.pack_into("<I", type_buf, 0, n_types)
    # Type 55 (sword) -> parent 45 (weapon); Type 56 (helm) -> parent 50 (anyarmor); Type 57 (potion) -> root.
    struct.pack_into("<hh", type_buf, 4 + 55 * 0xE4 + 4, 45, 0)
    struct.pack_into("<hh", type_buf, 4 + 56 * 0xE4 + 4, 50, 0)

    def make_items_bin(specs):
        buf = bytearray(4 + len(specs) * 0x1A8)
        struct.pack_into("<I", buf, 0, len(specs))
        for idx, (code, wtype, stackable) in enumerate(specs):
            base = 4 + idx * 0x1A8
            buf[base + 0x80:base + 0x84] = code.encode("latin1")
            struct.pack_into("<hh", buf, base + 0x11E, wtype, 0)
            buf[base + 0x132] = 1 if stackable else 0
        return bytes(buf)

    weapons = make_items_bin([("swd ", 55, False), ("jav ", 55, True)])
    armor = make_items_bin([("hlm ", 56, False)])
    misc = make_items_bin([("hp1 ", 57, False), ("gem ", 57, False), ("box ", 57, False)])
    return items.GameTables.from_bins(bytes(stat_buf), weapons, armor, misc, bytes(type_buf))


def _encode_compact_item(code: str, anim_mode: int, body_loc: int = 0, page: int = 0) -> bytes:
    bw = BitWriter()
    bw.write(0x4D4A, 16)
    bw.write(items.ITEMFLAG_COMPACT | items.ITEMFLAG_IDENTIFIED, 32)
    bw.write(101, 10)
    bw.write(anim_mode, 3)
    if anim_mode in (items.ANIM_GROUND, items.ANIM_DROPPED):
        bw.write(0, 16)
        bw.write(0, 16)
    else:
        bw.write(body_loc, 4)
        bw.write(0, 4)
        bw.write(0, 4)
        bw.write(page + 1, 3)
    bw.write(struct.unpack("<I", code.encode("latin1"))[0], 32)
    bw.write(0, 1)  # no realm data
    return bw.finish()


def _encode_extended_item(
    code: str,
    fingerprint: int,
    anim_mode: int,
    body_loc: int = 0,
    page: int = 0,
    is_armor: bool = False,
    is_weapon: bool = False,
    stackable: bool = False,
    used_sockets: int = 0,
    socketed_flag: bool = False,
    str_bonus: int | None = None,
    quantity: int = 15,
    identified: bool = True,
    durability: int | None = None,
    charges: int | None = None,
    quality: int = items.QUALITY_NORMAL,
) -> bytes:
    bw = BitWriter()
    bw.write(0x4D4A, 16)
    flags = (items.ITEMFLAG_IDENTIFIED if identified else 0) | (items.ITEMFLAG_SOCKETED if socketed_flag else 0)
    bw.write(flags, 32)
    bw.write(101, 10)
    bw.write(anim_mode, 3)
    if anim_mode in (items.ANIM_GROUND, items.ANIM_DROPPED):
        bw.write(0, 16)
        bw.write(0, 16)
    else:
        bw.write(body_loc, 4)
        bw.write(0, 4)
        bw.write(0, 4)
        bw.write(page + 1, 3)
    bw.write(struct.unpack("<I", code.encode("latin1"))[0], 32)
    bw.write(used_sockets, 3)
    bw.write(fingerprint, 32)
    bw.write(10, 7)  # ilvl
    bw.write(quality, 4)
    bw.write(0, 1)  # no variant
    bw.write(0, 1)  # no automagic
    if quality == items.QUALITY_MAGIC:
        bw.write(7, 11)
        bw.write(9, 11)
    bw.write(0, 1)  # no realm data
    if is_armor:
        bw.write(25, 11)  # armorclass
        bw.write(20, 8)  # maxdur
        bw.write(20 if durability is None else durability, 8)  # curdur
    elif is_weapon:
        bw.write(30, 8)  # maxdur
        bw.write(30 if durability is None else durability, 8)  # curdur
    if stackable:
        bw.write(quantity, 9)
    if socketed_flag:
        bw.write(2, 4)  # item_numsockets
    if str_bonus is not None:
        bw.write(0, 9)  # strength
        bw.write(str_bonus + 32, 7)
    if charges is not None:
        bw.write(204, 9)
        bw.write(54 << 6 | 3, 16)
        bw.write(20 << 8 | charges, 16)
    bw.write(0x1FF, 9)
    return bw.finish()


def _build_d2s(
    name: str,
    player_items: list[bytes],
    merc_items: list[bytes] | None = None,
    corpse_items: list[bytes] | None = None,
    golem_item: bytes | None = None,
    gold: int = 0,
) -> bytes:
    hdr = bytearray(0x14F)
    struct.pack_into("<II", hdr, 0, 0xAA55AA55, 0x60)
    hdr[0x14:0x24] = name.encode("latin1").ljust(16, b"\0")
    struct.pack_into("<IBBBB", hdr, 0x24, 0x20, 1, 16, 30, 10)
    if merc_items is not None:
        struct.pack_into("<IIHHI", hdr, 0xAF, 0, 0x12345678, 1, 0, 100)

    quests = bytearray(0x12A)
    struct.pack_into("<IIH", quests, 0, 0x216F6F57, 6, 0x12A)

    wps = bytearray(0x50)
    struct.pack_into("<HIH", wps, 0, 0x5357, 1, 0x50)
    for i in range(3):
        struct.pack_into("<H", wps, 8 + i * 24, 0x0102)

    intro = bytearray(0x34)
    struct.pack_into("<H", intro, 0, 0x7701)

    stat_bw = BitWriter()
    stat_bw.write(12, 9)  # level
    stat_bw.write(10, 7)
    if gold:
        stat_bw.write(14, 9)
        stat_bw.write(gold, 25)
    stat_bw.write(0x1FF, 9)
    stats = b"gf" + stat_bw.finish()

    skills = b"if" + bytes(30)

    def pack_list(blobs: list[bytes], top_count: int | None = None) -> bytes:
        n = len(blobs) if top_count is None else top_count
        return struct.pack("<HH", 0x4D4A, n) + b"".join(blobs)

    p_items = pack_list(player_items)
    if corpse_items is not None:
        corpse = struct.pack("<HHIII", 0x4D4A, 1, 0, 100, 200) + pack_list(corpse_items)
    else:
        corpse = struct.pack("<HH", 0x4D4A, 0)

    merc = b"jf" + (pack_list(merc_items) if merc_items is not None else b"")
    golem = b"kf" + (b"\x01" + golem_item if golem_item is not None else b"\x00")

    raw = bytearray(bytes(hdr) + bytes(quests) + bytes(wps) + bytes(intro) + stats + skills + p_items + corpse + merc + golem)
    struct.pack_into("<I", raw, 8, len(raw))
    struct.pack_into("<I", raw, 12, items.calc_checksum(bytes(raw)))
    return bytes(raw)


class TestChanged(unittest.TestCase):
    """The same number before and after, with other properties."""

    def compare(self, before: list[bytes], after: list[bytes], **other) -> dict:
        tables = _make_synthetic_tables()
        sides = [{"A": items.parse_d2s(_build_d2s("A", blobs), tables)} for blobs in (before, after)]
        for name, (b, a) in other.items():
            sides[0][name], sides[1][name] = (items.parse_d2s(_build_d2s(name, x), tables) for x in (b, a))
        return items.compare_players(*sides)

    def sword(self, number=0x11, **how) -> bytes:
        return _encode_extended_item("swd ", number, items.ANIM_EQUIPMENT, body_loc=4, is_weapon=True, **how)

    def change(self, before: dict, after: dict) -> tuple[dict, bool, bool]:
        res = self.compare([self.sword(**before)], [self.sword(**after)])
        self.assertEqual((res["lost"], res["doubled"], len(res["changed"])), ([], [], 1))
        got = res["changed"][0]
        self.assertEqual((got["item"], got["player"]), (("swd", 0x11), "A"))
        return got["what"], got["normal"], res["ok"]

    def test_the_same_item_is_not_changed(self):
        res = self.compare([self.sword(charges=5)], [self.sword(charges=5)])
        self.assertEqual((res["changed"], res["ok"]), ([], True))

    def test_what_play_changes_is_named_and_is_no_fault(self):
        self.assertEqual(self.change({"durability": 30}, {"durability": 12}), ({"durability": [30, 12]}, True, True))
        self.assertEqual(self.change({"identified": False}, {}), ({"identified": [False, True]}, True, True))
        self.assertEqual(self.change({"charges": 9}, {"charges": 8}), ({"charges": [(9,), (8,)]}, True, True))

    def test_other_properties_are_a_fault(self):
        self.assertEqual(self.change({"str_bonus": 5}, {"str_bonus": 6}), ({"stats": [((0, 37),), ((0, 38),)]}, False, False))
        self.assertEqual(self.change({}, {"identified": False}), ({"identified": [True, False]}, False, False))
        what, normal, ok = self.change({}, {"quality": items.QUALITY_MAGIC})
        self.assertEqual((what, normal, ok), ({"quality": [2, 4], "affixes": [(), (7, 9)]}, False, False))

    def test_filled_and_emptied_sockets(self):
        gem = _encode_compact_item("gem ", items.ANIM_IN_ITEM)
        empty, filled = self.sword(socketed_flag=True), self.sword(socketed_flag=True, used_sockets=1) + gem
        loose = _encode_compact_item("gem ", items.ANIM_CONTAINER)
        res = self.compare([empty, loose], [filled])
        self.assertEqual((res["ok"], res["lost"]), (True, []))
        self.assertEqual(res["changed"], [{"item": ("swd", 0x11), "player": "A", "what": {"sockets filled": [(), ("gem",)]}, "normal": True}])
        self.assertFalse(self.compare([filled], [empty, loose])["ok"])

    def test_changed_on_the_way_to_another_player(self):
        res = self.compare([self.sword(durability=9)], [], Bb=([], [self.sword(durability=8)]))
        self.assertEqual([(c["player"], c["what"]) for c in res["changed"]], [("Bb", {"durability": [9, 8]})])
        self.assertEqual(len(res["moved"]), 1)

    def test_another_code_under_the_same_number(self):
        helm = _encode_extended_item("hlm ", 0x11, items.ANIM_EQUIPMENT, body_loc=1, is_armor=True)
        res = self.compare([self.sword()], [helm])
        self.assertEqual((res["lost"], res["doubled"], res["ok"]), ([], [], False))
        self.assertEqual(res["changed"][0]["what"]["code"], ["swd", "hlm"])

    def test_one_of_two_with_the_same_number(self):
        res = self.compare([self.sword(durability=9), self.sword()], [self.sword(), self.sword(durability=7)])
        self.assertEqual([c["what"] for c in res["changed"]], [{"durability": [9, 7]}])


class TestItems(unittest.TestCase):
    def setUp(self):
        self.tables = _make_synthetic_tables()

    def test_blast_uncoded_literals_and_repeat(self):
        # Uncoded literals (0), dict=4; literals 'A','B', copy len=3 dist=2 -> 'ABABA', end len=519.
        bw = BitWriter()
        bw.write(0, 8)  # uncoded literals
        bw.write(4, 8)  # dict bits = 4
        bw.write(0, 1); bw.write(ord("A"), 8)
        bw.write(0, 1); bw.write(ord("B"), 8)
        # Length sym 0 (base=3, extra=0, len=2, code=0 -> inverted 0b11).
        bw.write(1, 1)  # length/distance marker
        bw.write(0b11, 2)  # sym 0 -> len=3
        # Dist symbol 0 (length 2, code 0 -> inverted 1,1) + 4 extra bits = 1 -> dist = (0<<4)+1+1 = 2.
        bw.write(0b11, 2)
        bw.write(1, 4)
        # End symbol 15 (base=264, extra=8, 264+255=519): sym 15 has length 7, code 0b1111111 -> inverted 0.
        bw.write(1, 1)
        bw.write(0, 7)
        bw.write(255, 8)
        self.assertEqual(items.blast_decompress(bw.finish()), b"ABABA")

    def test_parse_all_locations_and_socketed(self):
        pot = _encode_compact_item("hp1 ", items.ANIM_BELT)
        sword = _encode_extended_item("swd ", 0x11111111, items.ANIM_EQUIPMENT, body_loc=4, is_weapon=True, str_bonus=5)
        helm = _encode_extended_item("hlm ", 0x22222222, items.ANIM_CONTAINER, page=items.INVPAGE_STASH, is_armor=True, used_sockets=1, socketed_flag=True)
        gem = _encode_compact_item("gem ", items.ANIM_IN_ITEM)
        cube_item = _encode_extended_item("jav ", 0x33333333, items.ANIM_CONTAINER, page=items.INVPAGE_CUBE, is_weapon=True, stackable=True)
        inv_box = _encode_compact_item("box ", items.ANIM_CONTAINER, page=items.INVPAGE_INVENTORY)
        merc_helm = _encode_extended_item("hlm ", 0x44444444, items.ANIM_EQUIPMENT, body_loc=1, is_armor=True)
        golem_swd = _encode_extended_item("swd ", 0x55555555, items.ANIM_GROUND, is_weapon=True)
        corpse_swd = _encode_extended_item("swd ", 0x66666666, items.ANIM_EQUIPMENT, body_loc=4, is_weapon=True)

        # helm has 1 socketed child right after it, so top-level item count is 5 (pot, sword, helm, cube_item, inv_box).
        raw = _build_d2s(
            "Hero",
            [pot, sword, helm + gem, cube_item, inv_box],
            merc_items=[merc_helm],
            corpse_items=[corpse_swd],
            golem_item=golem_swd,
        )
        parsed = items.parse_d2s(raw, self.tables)
        self.assertEqual(parsed.name, "Hero")
        self.assertEqual(parsed.size, len(raw))

        by_loc = items.items_by_location(parsed)
        self.assertEqual(by_loc["belt"], Counter({("hp1", None): 1}))
        self.assertEqual(by_loc["body"], Counter({("swd", 0x11111111): 1}))
        self.assertEqual(by_loc["stash"], Counter({("hlm", 0x22222222): 1, ("gem", None): 1}))
        self.assertEqual(by_loc["cube"], Counter({("jav", 0x33333333): 1}))
        self.assertEqual(by_loc["inventory"], Counter({("box", None): 1}))
        self.assertEqual(by_loc["mercenary"], Counter({("hlm", 0x44444444): 1}))
        self.assertEqual(by_loc["corpse"], Counter({("swd", 0x66666666): 1}))
        self.assertEqual(by_loc["golem"], Counter({("swd", 0x55555555): 1}))

        ms = items.item_multiset(parsed)
        self.assertEqual(sum(ms.values()), 9)  # everything in the file, corpse and golem included
        self.assertEqual(sum(items.item_multiset(parsed, frozenset({"stash"})).values()), 2)

    def test_strict_errors(self):
        raw = _build_d2s("Hero", [_encode_compact_item("hp1 ", items.ANIM_BELT)])
        # Trailing byte with updated size and checksum must still fail strict end-of-parse check.
        extra = bytearray(raw + b"\x00")
        struct.pack_into("<I", extra, 8, len(extra))
        struct.pack_into("<I", extra, 12, items.calc_checksum(bytes(extra)))
        with self.assertRaises(items.D2SParseError):
            items.parse_d2s(bytes(extra), self.tables)

        # Truncated file must fail.
        with self.assertRaises(items.D2SParseError):
            items.parse_d2s(raw[:-1], self.tables)

        # Bad checksum must fail.
        bad_cs = bytearray(raw)
        bad_cs[12] ^= 1
        with self.assertRaises(items.D2SParseError):
            items.parse_d2s(bytes(bad_cs), self.tables)

        # Unknown item code must fail.
        bad_item = _build_d2s("Hero", [_encode_compact_item("zzz ", items.ANIM_BELT)])
        with self.assertRaises(items.D2SParseError):
            items.parse_d2s(bad_item, self.tables)

    def test_compare_players(self):
        before = {
            "A": Counter({("swd", 0xAA): 1, ("hp1", None): 3, ("hlm", 0xBB): 1}),
            "B": Counter({("hp1", None): 1}),
        }
        # Sword moved A->B, one potion moved A->B, helm lost from A, extra potion doubled on B.
        after = {
            "A": Counter({("hp1", None): 2}),
            "B": Counter({("swd", 0xAA): 1, ("hp1", None): 3}),
        }
        diff = items.compare_players(before, after)
        self.assertFalse(diff["ok"])
        self.assertEqual(diff["lost"], [{"item": ("hlm", 0xBB), "player": "A", "count": 1}])
        self.assertEqual(diff["doubled"], [{"item": ("hp1", None), "player": "B", "count": 1}])
        self.assertEqual(
            diff["moved"],
            [
                {"item": ("hp1", None), "from": "A", "to": "B", "count": 1},
                {"item": ("swd", 0xAA), "from": "A", "to": "B", "count": 1},
            ],
        )

        # Clean trade only -> ok=True.
        clean_after = {
            "A": Counter({("hp1", None): 2, ("hlm", 0xBB): 1}),
            "B": Counter({("swd", 0xAA): 1, ("hp1", None): 2}),
        }
        clean = items.compare_players(before, clean_after)
        self.assertTrue(clean["ok"])
        self.assertEqual(clean["lost"], [])
        self.assertEqual(clean["doubled"], [])
        self.assertEqual(len(clean["moved"]), 2)


    def test_compare_sees_corpse_cursor_golem_and_amounts(self):
        def sword(mode):
            return _encode_extended_item("swd ", 0x11111111, mode, is_weapon=True)

        def javelins(n):
            return _encode_extended_item("jav ", 0x22222222, items.ANIM_CONTAINER, is_weapon=True, stackable=True, quantity=n)

        def diff(before, after):
            return items.compare_players(
                {"A": items.parse_d2s(before, self.tables)}, {"A": items.parse_d2s(after, self.tables)}
            )

        carried = sword(items.ANIM_CONTAINER)
        base = _build_d2s("Hero", [carried, javelins(15)])
        self.assertTrue(diff(base, base)["ok"])
        for doubled in (
            _build_d2s("Hero", [carried, javelins(15)], corpse_items=[sword(items.ANIM_EQUIPMENT)]),
            _build_d2s("Hero", [carried, javelins(15), sword(items.ANIM_CURSOR)]),
            _build_d2s("Hero", [carried, javelins(15)], golem_item=sword(items.ANIM_GROUND)),
        ):
            self.assertEqual([e["count"] for e in diff(base, doubled)["doubled"]], [1])
            self.assertEqual([e["count"] for e in diff(doubled, base)["lost"]], [1])

        fewer = diff(base, _build_d2s("Hero", [carried, javelins(14)]))
        self.assertFalse(fewer["ok"])
        self.assertEqual(fewer["amounts"], [{"what": "jav", "before": 15, "after": 14}])
        poorer = diff(_build_d2s("Hero", [carried], gold=500), _build_d2s("Hero", [carried], gold=499))
        self.assertEqual(poorer["amounts"], [{"what": "character gold", "before": 500, "after": 499}])

    def test_compare_refuses_unlike_players_and_names_ambiguous(self):
        one = Counter({("swd", 0xAA): 1})
        for before, after in (({}, {}), ({"A": one}, {}), ({"A": one}, {"A": one, "B": one})):
            with self.assertRaises(ValueError):
                items.compare_players(before, after)
        both = {"A": one, "B": one}
        self.assertEqual(items.compare_players(both, both)["ambiguous"], [("swd", 0xAA)])


class TestNetParsing(unittest.TestCase):
    def test_parse_tc_qdisc(self):
        sample = (
            "qdisc prio 1: root refcnt 2 bands 3 priomap 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n"
            "qdisc netem 30: parent 1:3 limit 1000 delay 100ms 15ms loss 5%\n"
            "qdisc netem 8001: root refcnt 2 limit 1000 delay 1.5s\n"
            "qdisc netem 8002: root refcnt 2 limit 1000 delay 500us loss 0.5%\n"
        )
        parsed = net.parse_tc_qdisc(sample)
        self.assertEqual(len(parsed), 4)
        self.assertEqual(parsed[0].kind, "prio")
        self.assertEqual(parsed[1].parent, "parent 1:3")
        self.assertEqual(parsed[1].delay_ms, 100.0)
        self.assertEqual(parsed[1].jitter_ms, 15.0)
        self.assertEqual(parsed[1].loss_pct, 5.0)
        self.assertEqual(parsed[2].delay_ms, 1500.0)
        self.assertAlmostEqual(parsed[3].delay_ms, 0.5)
        self.assertEqual(parsed[3].loss_pct, 0.5)

    def test_parse_ping_output(self):
        ok_out = (
            "PING 127.0.0.1 (127.0.0.1) 56(84) bytes of data.\n"
            "--- 127.0.0.1 ping statistics ---\n"
            "10 packets transmitted, 9 received, 10% packet loss, time 502ms\n"
            "rtt min/avg/max/mdev = 199.100/200.500/202.300/1.200 ms\n"
        )
        st = net.parse_ping_output(ok_out)
        self.assertEqual((st.transmitted, st.received, st.loss_pct), (10, 9, 10.0))
        self.assertEqual((st.min_ms, st.avg_ms, st.max_ms), (199.1, 200.5, 202.3))

        lost_out = "3 packets transmitted, 0 received, 100% packet loss, time 2050ms\n"
        st2 = net.parse_ping_output(lost_out)
        self.assertEqual((st2.transmitted, st2.received, st2.loss_pct, st2.avg_ms), (3, 0, 100.0, None))

        with self.assertRaises(net.NetError):
            net.parse_ping_output("not ping output")

    def test_command_builders_and_validation(self):
        self.assertEqual(
            net.build_apply_cmd(delay_ms=100, loss_pct=5),
            ["tc", "qdisc", "replace", "dev", "lo", "root", "netem", "delay", "100ms", "loss", "5%"],
        )
        with self.assertRaises(ValueError):
            net.build_netem_params(0, 0, 0)
        with self.assertRaises(ValueError):
            net.build_netem_params(delay_ms=0, jitter_ms=10)
        with self.assertRaises(ValueError):
            net.build_netem_params(loss_pct=101)

        ip_cmds = net.build_slow_guest_cmds(addr="127.0.0.2", delay_ms=80)
        self.assertEqual(len(ip_cmds), 4)
        self.assertIn("127.0.0.2/32", ip_cmds[2])
        self.assertIn("127.0.0.2/32", ip_cmds[3])

        port_cmds = net.build_slow_guest_cmds(port=40001, loss_pct=5)
        self.assertEqual(len(port_cmds), 4)
        self.assertIn("dport", port_cmds[2])
        self.assertIn("sport", port_cmds[3])

        with self.assertRaises(ValueError):
            net.build_slow_guest_cmds(addr="192.0.2.5", delay_ms=10)
        with self.assertRaises(ValueError):
            net.build_slow_guest_cmds(addr="127.0.0.2", port=4000, delay_ms=10)
        with self.assertRaises(ValueError):
            net.build_slow_guest_cmds(delay_ms=10)
        with self.assertRaises(ValueError):
            net.build_slow_guest_cmds(port=0, delay_ms=10)


class TestBenchHelpers(unittest.TestCase):
    def _bench(self, out, saves):
        cfg = bench.BenchConfig(pathlib.Path("/nonexistent"), None, None, pathlib.Path(saves), pathlib.Path(out))
        return bench.Bench(cfg, min_mem_gib=0)

    def test_refuses_real_network_and_overlapping_folders(self):
        with tempfile.TemporaryDirectory() as tmp:
            with mock.patch.object(bench, "is_loopback_only_netns", return_value=False):
                with self.assertRaises(bench.BenchError):
                    self._bench(tmp + "/out", tmp + "/saves")
            with mock.patch.object(bench, "is_loopback_only_netns", return_value=True):
                for out, saves in (("/s", "/s"), ("/s/out", "/s"), ("/s", "/s/saves")):
                    with self.assertRaises(bench.BenchError):
                        self._bench(tmp + out, tmp + saves)

    def test_connected_counts_clients_not_connections(self):
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(bench, "is_loopback_only_netns", return_value=True):
            b = self._bench(tmp + "/out", tmp + "/saves")
            self.addCleanup(b.stop_all)
            for name, pid in (("A", 11), ("B", 12)):
                b.clients[name] = mock.Mock(pid=pid, proc=None, **{"alive.return_value": True})
            twice = {"listening": True, "estab_count": 2, "estab_peers": [], "client_pids": {11: [("a", "b"), ("c", "b")]}}
            with mock.patch.object(bench, "tcp_state", return_value=twice), self.assertRaises(TimeoutError):
                b.wait_connected(2, timeout=0.1)
            each = {**twice, "client_pids": {11: [("a", "b")], 12: [("c", "b")]}}
            with mock.patch.object(bench, "tcp_state", return_value=each):
                self.assertEqual(b.wait_connected(2, timeout=0.1), each)

    def test_missing_env_skips(self):
        ns = argparse.Namespace(binary=None, data_d2=None, data_median=None, saves=None, out=None)
        with mock.patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(bench.BenchSkipped) as ctx:
                bench.BenchConfig.from_args(ns, need_games=("d2",))
        msg = str(ctx.exception)
        self.assertTrue(msg.startswith("skipped:"))
        self.assertIn("D2BENCH_BIN", msg)
        self.assertIn("D2BENCH_DATA_D2", msg)
        self.assertIn("D2BENCH_SAVES", msg)
        self.assertIn("D2BENCH_OUT", msg)

    def test_esc_menu_needs_its_gold_line(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "a.bmp"
            im = Image.new("RGB", (800, 600), (20, 30, 15))
            im.paste((200, 200, 200), (250, 78, 390, 138))  # a question of another player, elsewhere on the screen
            im.save(path)
            self.assertFalse(bench.is_esc_menu_image(path))
            im.paste((200, 170, 90), (300, 300, 360, 315))
            im.save(path)
            self.assertTrue(bench.is_esc_menu_image(path))

    def test_memory_guard(self):
        with mock.patch.object(bench, "available_memory_bytes", return_value=8 * (1024 ** 3)):
            with self.assertRaises(bench.InsufficientMemoryError):
                bench.check_memory(12)
        with mock.patch.object(bench, "available_memory_bytes", return_value=16 * (1024 ** 3)):
            self.assertAlmostEqual(bench.check_memory(12), 16.0)

    def test_rename_save_updates_checksum(self):
        tables = _make_synthetic_tables()
        raw = _build_d2s("Alpha", [_encode_compact_item("hp1 ", items.ANIM_BELT)])
        renamed = bench.rename_save_bytes(raw, "Bravo")
        parsed = items.parse_d2s(renamed, tables)
        self.assertEqual(parsed.name, "Bravo")
        with self.assertRaises(ValueError):
            bench.rename_save_bytes(raw, "X")


if __name__ == "__main__":
    unittest.main()
