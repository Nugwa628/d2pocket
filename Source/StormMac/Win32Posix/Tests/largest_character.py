#!/usr/bin/env python3
"""largest_character.py REAL_TEST [ADDED]: the largest character that the game's own items allow must stay under kMostToJoin of WifiLimits.h.
REAL_TEST is d2_save_check_real_test, RD_TEST_DATA_DIR names the game files: it writes their tables out, and checks the character that is made
from them. Every place in bag, stash and cube holds the item with the most bytes per place, its sockets the longest jewel; worn, second hands,
body, mercenary, belt, hand and golem are full too. ADDED: properties of so many cube recipes that add to an item go on each item (default 0).
What a recipe asks for, levels and rarity are ignored: rather too large than too small."""
import collections
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROW = {"itemtypes": 0xE4, "itemstatcost": 0x144, "properties": 0x2E, "weapons": 0x1A8, "armor": 0x1A8, "misc": 0x1A8, "uniqueitems": 0x14C,
       "setitems": 0x1B8, "magicsuffix": 0x90, "magicprefix": 0x90, "automagic": 0x90, "cubemain": 0x148, "inventory": 0xF0, "skills": 0x23C,
       "monstats": 0x1A8, "montype": 0xC, "hireling": 0x118}
WEAPON, ARMOR, SHIELD, SOCKET_FILLER, CHARM = 45, 50, 51, 53, 13  # item types
MAGIC, SET, RARE, UNIQUE, CRAFTED, TEMPERED, NORMAL = 4, 5, 6, 7, 8, 9, 2
MOST_BITS = (0xFC - 0xD) * 8  # what the server can send of one item: above it the check refuses
FIRST_OF = {18: 17, 49: 48, 51: 50, 53: 52, 55: 54, 56: 54, 58: 57, 59: 57}  # properties written together, by the first
TOGETHER = {17: 2, 48: 2, 50: 2, 52: 2, 54: 3, 57: 3}
END = 0x1FF


def at(kind, row, offset):
    return struct.unpack_from("<" + kind, row, offset)[0]


class Bits:
    def __init__(self):
        self.value = self.count = 0

    def put(self, *pairs):
        for value, count in pairs:
            self.value |= (int(value) & (1 << count) - 1) << self.count
            self.count += count
        return self

    def bytes(self):
        return self.value.to_bytes((self.count + 7) // 8, "little")


class Game:
    def __init__(self, folder, added):
        self.added = added
        for name, size in ROW.items():
            data = (Path(folder) / (name + ".bin")).read_bytes()
            setattr(self, name, [data[4 + i * size:4 + (i + 1) * size] for i in range(at("I", data, 0))])
        self.items = self.weapons + self.armor + self.misc
        self.kinds = [self.with_parents(i) for i in range(len(self.itemtypes))]
        self.of = [self.kinds[at("h", r, 0x11E)] | (self.kinds[at("h", r, 0x120)] if at("h", r, 0x120) > 0 else frozenset()) for r in self.items]
        self.uniques, self.sets = collections.defaultdict(list), collections.defaultdict(list)
        for r in self.uniqueitems:
            if at("i", r, 0x2C) & 1:
                self.uniques[r[0x28:0x2C]].append(self.listed(r, 0x8C, 12))
        for r in self.setitems:
            self.sets[r[0x28:0x2C]].append((self.listed(r, 0x88, 9), [self.listed(r, 0x88 + 16 * (9 + 2 * k), 2) for k in range(5)]))
        self.affixes = {name: [(at("H", r, 0x54), at("i", r, 0x5C), r[0x64], {x for x in struct.unpack_from("<7h", r, 0x6A) if x > 0},
                                {x for x in struct.unpack_from("<5h", r, 0x78) if x > 0}, self.listed(r, 0x24, 3)) for r in getattr(self, name)]
                        for name in ("magicprefix", "magicsuffix", "automagic")}
        self.recipes = []  # what goes in first, what comes out, its quality, its item, what it adds, the condition
        for r in self.cubemain:
            for o in range(3 if r[0] else 0):
                out = r[0x4C + 0x54 * o:0x4C + 0x54 * (o + 1)]
                adds = self.merged(self.adds(at("i", out, 0x18 + 12 * j), at("h", out, 0x1C + 12 * j), 0, at("h", out, 0x20 + 12 * j)) for j in range(5))
                if adds:
                    self.recipes.append((struct.unpack_from("<HHHBB", r, 0x14 + 8 * o), out[8], out[6], at("H", out, 2), adds, at("i", r, 4)))
        self.memo = {}
        fillers = [i for i in range(len(self.items)) if SOCKET_FILLER in self.of[i]]
        self.jewel = max((self.write(i, mode=6) for i in fillers), key=len)

    def with_parents(self, kind):
        found, open_ = set(), [kind]
        while open_:
            k = open_.pop()
            if k > 0 and k not in found:
                found.add(k)
                open_ += [at("h", self.itemtypes[k], 4), at("h", self.itemtypes[k], 6)]
        return frozenset(found)

    # ---- properties: {(number, subject): bits} ----

    def width(self, stat):
        rows = self.itemstatcost
        if not 0 <= stat < len(rows) or not rows[stat][0x19]:
            return 0
        return 9 + at("i", rows[stat], 0x24) + sum(rows[stat + i][0x19] for i in range(TOGETHER.get(stat, 1)))

    def adds(self, prop, param, low, high):
        found = {}
        if not 0 <= prop < len(self.properties):
            return found
        row = self.properties[prop]
        for j in range(7):
            how, stat = row[0x18 + j], at("h", row, 0x20 + 2 * j)
            if not 1 <= how <= 24 and how != 36:
                break
            stats = {5: [21, 23, 159], 6: [22, 24, 160], 7: [17, 22, 24, 160], 14: [], 23: [], 20: [152]}.get(how, [stat])
            if how == 15 and stat == 21:
                stats = [21, 23, 159]
            elif how in (16, 17) and stat == 22:
                stats = [22, 24, 160]
            for s in stats:
                s = FIRST_OF.get(s, s)
                if self.width(s):
                    subject = self.subject(s, param, at("H", row, 8 + 2 * j), high if how in (11, 19) else 0)
                    if subject is not None:
                        found[(s, subject)] = self.width(s)
                    if s == 57 and self.width(326):
                        found[(326, 0)] = self.width(326)
        return found

    def subject(self, stat, param, value, level):
        row = self.itemstatcost[stat]
        size, encode = at("i", row, 0x24), row[0x30]
        if not size:
            return 0
        n = value if stat == 83 else param << 6 | (level if 0 < level < 64 else 1) if encode in (2, 3) else param
        n &= (1 << size) - 1 & 0xFFFF
        most = {83: 7, 97: len(self.skills), 107: len(self.skills), 151: len(self.skills), 155: len(self.monstats), 179: len(self.montype),
                180: len(self.montype)}.get(stat)
        ok = n < most if most else n >> 3 < 7 and n & 7 < 3 if stat == 188 else n < len(self.skills) if encode == 1 \
            else n >> 6 < len(self.skills) if encode in (2, 3) else True
        return n if ok else None

    def listed(self, row, offset, count):
        return self.merged(self.adds(*struct.unpack_from("<4i", row, offset + 16 * j)) for j in range(count))

    @staticmethod
    def merged(lists):
        found = {}
        for one in lists:
            found.update(one)
        return found

    def longest(self, name, kinds, rare, count):
        fit = [x for x in self.affixes[name] if (x[0] or name == "automagic") and (x[2] or not rare) and x[3] & kinds and not x[4] & kinds]
        groups, found = set(), []
        for x in sorted(fit, key=lambda x: -sum(x[5].values())):
            if x[1] not in groups and len(found) < count:
                groups.add(x[1])
                found.append(x[5])
        return found

    # ---- items ----

    def best(self, i):
        """The quality with the most to write, its bits, its properties, a set's further lists."""
        row, kinds = self.items[i], self.of[i]
        size = lambda d: sum(d.values())
        recipes = [c for c in self.recipes if (c[0][0] & 1 and c[0][1] in (i, 0xFFFF)) or (c[0][0] & 2 and c[0][1] in kinds)]
        auto = self.longest("automagic", kinds, False, 1) if at("H", row, 0xF8) else []
        magic = self.merged(self.longest("magicprefix", kinds, False, 1) + self.longest("magicsuffix", kinds, False, 1) + auto)
        rare = self.merged(self.longest("magicprefix", kinds, True, 3) + self.longest("magicsuffix", kinds, True, 3) + auto)
        ways = [(3, NORMAL, self.merged(auto), []), (22, MAGIC, magic, []), (88, RARE, rare, [])]
        ways += [(12, UNIQUE, self.merged([d] + auto), []) for d in self.uniques[row[0x80:0x84]]]
        ways += [(17, SET, self.merged([d] + auto), more) for d, more in self.sets[row[0x80:0x84]]]
        ways += [(88, c[2], {**rare, **c[4]}, []) for c in recipes if c[1] == 0xFF and c[2] in (CRAFTED, TEMPERED)]
        ways += [(88, c[2], {**rare, **c[4]}, []) for c in self.recipes if c[1] == 0xFC and c[3] == i and c[2] in (CRAFTED, TEMPERED)]
        return max(ways, key=lambda w: w[0] + size(w[2]) + sum(9 + size(d) for d in w[3] if d))[1:]

    def add_recipes(self, i, quality, props):
        fit = [c for c in self.recipes if c[1] == 0xFE and c[0][0] & 2 and c[0][1] in self.of[i] and c[0][3] in (0, quality) and c[5] == 0]
        found, used = {}, 0
        for c in sorted(fit, key=lambda c: -sum(c[4].values())):
            if used < self.added and set(c[4]) - set(found):
                found.update(c[4])
                used += 1
        return {**props, **found}

    def sockets(self, i):
        row = self.items[i]
        return min(6, row[0x10F] * row[0x110], row[0x138], self.itemtypes[at("h", row, 0x11E)][0x1C]) if row[0x137] else 0

    def put_properties(self, w, props):
        rows = self.itemstatcost
        for stat, subject in sorted(props):
            w.put((stat, 9), (subject, at("i", rows[stat], 0x24)))
            w.put(*((at("i", rows[stat + j], 0x1C) + 1, rows[stat + j][0x19]) for j in range(TOGETHER.get(stat, 1))))
        w.put((END, 9))

    def write(self, i, mode=0, slot=0, x=0, y=0, page=-1):
        row, kinds, stats = self.items[i], self.of[i], self.itemstatcost
        kind = self.itemtypes[at("h", row, 0x11E)]
        filled = self.sockets(i) if mode != 6 else 0
        stat = lambda s, value: (at("i", stats[s], 0x1C) + value, stats[s][0x19])
        w = Bits().put((0x4D4A, 16), (0x800010 | (0x200000 if row[0x143] else 0) | (0x800 if filled else 0), 32), (101, 10), (mode, 3), (slot, 4),
                       (x, 4), (y, 4), (page + 1, 3), (at("i", row, 0x80), 32))
        if row[0x143]:
            return w.put((0, 1)).bytes()
        if i not in self.memo:
            self.memo[i] = self.best(i)
        quality, props, more = self.memo[i]
        if self.added:
            props = self.add_recipes(i, quality, props)
        w.put((filled, 3), (0x1234567, 32), (99, 7), (quality, 4), (kind[0x23] > 0, 1), (0, 3 if kind[0x23] else 0), (1, 1), (1, 11))
        if quality in (UNIQUE, SET):
            w.put((0, 12))
        elif quality == MAGIC:
            w.put((1, 11), (1, 11))
        elif quality != NORMAL:
            w.put((1, 8), (1, 8), *([(1, 1), (1, 11)] * 6 if quality != TEMPERED else []))
        elif CHARM in kinds:
            w.put((1, 1), (1, 11))
        w.put((0, 1))
        if ARMOR in kinds:
            w.put(stat(31, 1))
        if ARMOR in kinds or WEAPON in kinds:
            w.put(stat(73, 20), stat(72, 20))
        if row[0x132]:
            w.put((1, 9))
        if filled:
            w.put(stat(194, filled))
        if quality == SET:
            w.put((sum(1 << k for k, d in enumerate(more) if d), 5))
        room = MOST_BITS + 16 + 1 + 32 - w.count - 9 - 17 - sum(9 + sum(d.values()) for d in more)
        props = dict(props)
        while sum(props.values()) > room:
            props.popitem()
        self.put_properties(w, props)
        for d in more if quality == SET else []:
            if d:
                self.put_properties(w, d)
        return w.bytes() + (self.jewel * filled if filled else b"")

    # ---- the character ----

    def character(self):
        items, sizes = self.items, {}
        for i, row in enumerate(items):
            if row[0x10F] * row[0x110] > 0 and at("i", row, 0x80) and not row[0x12A] and len(self.write(i, page=0)) <= 1022:
                sizes[i] = len(self.write(i, page=0))
        cells = lambda i: items[i][0x10F] * items[i][0x110]
        good = sorted(sizes, key=lambda i: -sizes[i] / cells(i))
        kind = lambda i, offset: self.itemtypes[at("h", items[i], 0x11E)][offset]
        fits = lambda i, slot: slot in (kind(i, 0xA), kind(i, 0xB))
        longest = lambda some: max(some, key=sizes.get, default=None)
        box = next(i for i, row in enumerate(items) if row[0x80:0x84] == b"box ")
        shapes = []
        for i in good:
            if all((items[i][0x10F], items[i][0x110]) != (items[k][0x10F], items[k][0x110]) for k in shapes):
                shapes.append(i)
        self.places = 0

        def lay(page, grid, taken):
            wide, high, found = self.inventory[grid][0x10], self.inventory[grid][0x11], []
            for i in shapes:
                a, b = items[i][0x10F], items[i][0x110]
                for y in range(high - b + 1):
                    for x in range(wide - a + 1):
                        here = {(x + p, y + q) for p in range(a) for q in range(b)}
                        if not here & taken:
                            taken |= here
                            found.append(self.write(i, x=x, y=y, page=page))
                            self.places += len(here)
            return found

        def outfit(hands):
            worn = [(longest(i for i in good if fits(i, slot)), slot) for slot in (1, 2, 3, 6, 7, 8, 9, 10)]
            weapon = longest(i for i in good if fits(i, 4) and WEAPON in self.of[i] and not items[i][0x11C] and at("h", self.itemtypes[at("h", items[i], 0x11E)], 0xC) <= 0
                             and at("h", self.itemtypes[at("h", items[i], 0x11E)], 0xE) <= 0)
            shield = longest(i for i in good if fits(i, 5) and SHIELD in self.of[i])
            worn += [pair for a, b in hands for pair in ((weapon, a), (shield, b))]
            return [self.write(i, mode=1, slot=slot) for i, slot in worn if i is not None]

        own = [self.write(box, page=4)] + lay(0, 0, set()) + lay(4, 12, {(0, 0), (1, 0), (0, 1), (1, 1)}) + lay(3, 9, set())
        both = ((4, 5), (11, 12))
        small = longest(i for i in good if kind(i, 0x19) and cells(i) == 1)
        belt = [self.write(small, mode=2, x=k) for k in range(16)] if small is not None else []
        big = longest(good)
        own += outfit(both) + belt + [self.write(big, mode=4)]
        listed = lambda some: b"JM" + struct.pack("<H", len(some)) + b"".join(some)

        class_of = [row[0xC] for row in self.skills]
        skill_count = max(class_of.count(c) for c in range(7))
        golem_class, skills = class_of[90], bytearray(skill_count)
        if golem_class < 7:
            skills[class_of[:90].count(golem_class)] = 1
        head = bytearray(0x14F)
        put = lambda offset, value, count: head.__setitem__(slice(offset, offset + count), value.to_bytes(count, "little"))
        put(0, 0xAA55AA55, 4), put(4, 0x60, 4), put(0x24, 0x20, 4), put(0x2C, 0x5F000000, 4), put(0xAB, 7, 4)
        head[0x14:0x18], head[0x28:0x2C], head[0xA8] = b"Full", bytes((golem_class if golem_class < 7 else 2, 0x10, skill_count, 99)), 0x80
        for offset in range(0x38, 0x78, 4):
            put(offset, 0xFFFF, 2)
        put(0xB3, 9, 4), put(0xB9, at("i", self.hireling[0], 4), 2), put(0xBB, 1000, 4)
        quests, ways, npcs = bytearray(298), bytearray(80), bytearray(52)
        quests[:10], ways[:8], npcs[:4] = b"Woo!" + struct.pack("<IH", 6, 298), b"WS" + struct.pack("<IH", 1, 80), b"\x01\x77" + struct.pack("<H", 52)
        for k in range(3):
            ways[8 + 24 * k:10 + 24 * k] = b"\x02\x01"
        w = Bits()
        for s, row in enumerate(self.itemstatcost):
            if row[0xA]:
                w.put((s, 9), (0, row[0xB]), ({12: 99, 14: 990000, 15: 2500000}.get(s, 100 if s < 4 else 100 << 8 if 6 <= s <= 11 else 0), row[0xA]))
        golem = self.write(big, mode=1, slot=4) if golem_class < 7 else b""
        a = bytes(head) + quests + ways + npcs + b"gf" + w.put((END, 9)).bytes() + b"if" + skills + listed(own) + b"JM\1\0" + bytes(12) + \
            listed(outfit(both)) + b"jf" + listed(outfit(((4, 5),))) + b"kf" + bytes([bool(golem)]) + golem
        a, total = bytearray(a), 0
        a[8:12] = len(a).to_bytes(4, "little")
        for x in a:
            total = (total << 1 | total >> 31) + x & 0xFFFFFFFF
        a[12:16] = total.to_bytes(4, "little")
        return bytes(a)


def main():
    real_test, added = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 0
    limits = (Path(__file__).resolve().parent.parent / "WifiLimits.h").read_text()
    limit = int(re.search(r"kMostToJoin = (\w+);", limits)[1], 0)
    with tempfile.TemporaryDirectory() as folder:
        def run(**more):
            done = subprocess.run([real_test], env={**os.environ, **more}, capture_output=True, text=True, timeout=300)
            if "skipped:" in done.stdout:
                print(done.stdout)
                sys.exit(0)
            return done
        run(D2_SAVE_CHECK_TABLES_TO=folder)
        game = Game(folder, added)
        a = game.character()
        (Path(folder) / "Full.d2s").write_bytes(a)
        done = run(D2_SAVE_CHECK_FILES=folder, D2_SAVE_CHECK_TABLES_TO="", D2_SAVE_CHECK_ONCE="1")
    print(f"the largest character: {len(a)} bytes, {game.places} places filled; {limit} may join")
    if done.returncode or "1 real characters" not in done.stdout:
        sys.exit("the check doesn't take it:\n" + done.stdout[-2000:] + done.stderr[-2000:])
    if len(a) > limit - 4096:
        sys.exit("less than 4 KB are left to the limit")


if __name__ == "__main__":
    main()
