#!/usr/bin/env python3
"""old_saves.py LOAD_TEST MPQ_DIR: characters of the two oldest formats load with all their items, and cut off at any byte they stop nothing.
LOAD_TEST is d2_save_load_test, best built with the address checker: it gives each file to the game in a block of just its size."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

IDENTIFIED, COMPACT, NEW_RECORD = 0x10, 0x200000, 0x100000


class Bits:
    def __init__(self):
        self.value = self.count = 0

    def put(self, value, count):
        self.value |= (value & (1 << count) - 1) << self.count
        self.count += count
        return self

    def bytes(self):
        return self.value.to_bytes((self.count + 7) // 8, "little")


def code(text):
    return int.from_bytes(text.encode().ljust(4), "little")


def record_47(text, x, worn=0):
    b = Bits().put(IDENTIFIED | COMPACT | NEW_RECORD, 32).put(1, 10).put(worn, 5).put(1 if worn else 0, 3)
    return b"JM" + b.put(x, 5).put(0, 3).put(0, 8).put(code(text), 32).bytes()


def record_5b(text, x):
    b = Bits().put(IDENTIFIED | COMPACT, 32).put(1, 10).put(0, 3).put(0, 4).put(x, 4).put(0, 4).put(1, 3)
    return b"JM" + b.put(code(text), 32).put(0, 1).bytes()


def save(version):
    record = record_47 if version == 0x47 else record_5b
    items = b"JM" + struct.pack("<H", 3) + b"".join(record("hp1", x) for x in range(3))
    head = bytearray(0x82)
    struct.pack_into("<II16sIHHHH", head, 0, 0xAA55AA55, version, b"Olga", 0x20, 200, 16, 0x82, 1)
    head[0x46:0x58] = b"\xff\0" * 8 + b"\0\0"
    quests = b"Woo!" + struct.pack("<IH", 6, 298) + bytes(3 * 96)
    ways = b"WS" + struct.pack("<IH", 1, 80) + (struct.pack("<HH", 0x102, 1) + bytes(20)) * 3
    people = b"\x01\x77" + struct.pack("<H", 52) + bytes(48)
    stats = [20, 25, 20, 15, 0, 0, 40 << 8, 40 << 8, 30 << 8, 30 << 8, 80 << 8, 80 << 8, 2, 600, 11, 12]
    stats = b"gf" + b"\xff\xff\0" + struct.pack("<16I", *stats)
    skills = b"if" + bytes(30)
    bodies = b"JM\0\0"
    if version == 0x47:
        rest = b"JM" + bytes(6)
    else:
        rest = b"\0" + struct.pack("<BBI", 0xFF, 0, 0) * 8 + bytes(8)
    parts = [bytes(head), quests, ways, people, stats, skills, items, bodies, rest]
    return b"".join(parts), len(b"".join(parts[:7]))


def main():
    binary, data = sys.argv[1:3]
    if not Path(data, "d2data.mpq").is_file() and not Path(data, "D2DATA.MPQ").is_file():
        print("SKIP: no game archives")
        return 0
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        whole = {}
        for version in (0x47, 0x5B):
            data_, items_end = save(version)
            for size in range(len(data_) + 1):
                Path(folder, f"{version:02x}-{size:04}.d2s").write_bytes(data_[:size])
            wrong = bytearray(data_)
            wrong[0x22] = 7
            Path(folder, f"{version:02x}-class.d2s").write_bytes(wrong)
            whole[f"{version:02x}"] = (len(data_), items_end)
        r = subprocess.run([binary, "--mpq", data, "--jobs", "8", folder], capture_output=True, text=True)
        seen = 0
        for line in r.stdout.splitlines():
            if ".d2s\t" not in line:
                continue
            seen += 1
            name, status, error, items, *rest = line.split("\t")
            version, size = Path(name).stem.split("-")
            total, items_end = whole[version]
            loaded = status.startswith("loaded")
            if size == "class":
                good = status.startswith("refused") and error == "4"
            elif int(size) >= items_end:
                good = loaded and items == "3"
            else:
                good = loaded or status.startswith("refused")
            if not good:
                failures += 1
                if failures <= 25:
                    print(f"FAIL {version} {size} of {total}: {status} {error}, {items} items {' '.join(rest)[:160]}")
        if seen != sum(n + 2 for n, _ in whole.values()):
            print(f"FAIL: {seen} files tested\n{r.stderr[-1500:]}")
            failures += 1
    print(f"{seen} saves, {failures} failures")
    return 1 if failures else 0


sys.exit(main())
