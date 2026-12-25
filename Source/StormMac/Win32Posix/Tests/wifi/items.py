#!/usr/bin/env python3
"""Strict Diablo II 1.14d / Median XL .d2s item reader and multiset comparator."""

from collections import Counter
from dataclasses import dataclass, field
import bz2
import os
import pathlib
import struct
import sys
import zlib

ITEMTYPE_GOLD = 4
ITEMTYPE_PLAYER_BODY_PART = 7
ITEMTYPE_CHARM = 13
ITEMTYPE_BOOK = 18
ITEMTYPE_SCROLL = 22
ITEMTYPE_BODY_PART = 40
ITEMTYPE_WEAPON = 45
ITEMTYPE_ANY_ARMOR = 50

ITEMFLAG_IDENTIFIED = 0x00000010
ITEMFLAG_BROKEN = 0x00000100
ITEMFLAG_SOCKETED = 0x00000800
ITEMFLAG_BODYPART = 0x00010000
ITEMFLAG_COMPACT = 0x00200000
ITEMFLAG_ETHEREAL = 0x00400000
ITEMFLAG_PLAYERNAME = 0x01000000
ITEMFLAG_CRUDE = 0x02000000
ITEMFLAG_RUNEWORD = 0x04000000

FLAG_TRAITS = {"identified": ITEMFLAG_IDENTIFIED, "broken": ITEMFLAG_BROKEN, "ethereal": ITEMFLAG_ETHEREAL}

QUALITY_LOW = 1
QUALITY_NORMAL = 2
QUALITY_SUPERIOR = 3
QUALITY_MAGIC = 4
QUALITY_SET = 5
QUALITY_RARE = 6
QUALITY_UNIQUE = 7
QUALITY_CRAFTED = 8
QUALITY_TAMPERED = 9

ANIM_CONTAINER = 0
ANIM_EQUIPMENT = 1
ANIM_BELT = 2
ANIM_GROUND = 3
ANIM_CURSOR = 4
ANIM_DROPPED = 5
ANIM_IN_ITEM = 6

INVPAGE_INVENTORY = 0
INVPAGE_CUBE = 3
INVPAGE_STASH = 4

UNITSTAT_STRENGTH = 0
UNITSTAT_ENERGY = 1
UNITSTAT_DEXTERITY = 2
UNITSTAT_VITALITY = 3
UNITSTAT_MAXHP = 7
UNITSTAT_MAXMANA = 9
UNITSTAT_ITEM_MAXDAMAGE_PERCENT = 17
UNITSTAT_ITEM_MINDAMAGE_PERCENT = 18
UNITSTAT_GOLD = 14
UNITSTAT_GOLDBANK = 15
UNITSTAT_ARMORCLASS = 31
UNITSTAT_FIREMINDAM = 48
UNITSTAT_FIREMAXDAM = 49
UNITSTAT_LIGHTMINDAM = 50
UNITSTAT_LIGHTMAXDAM = 51
UNITSTAT_MAGICMINDAM = 52
UNITSTAT_MAGICMAXDAM = 53
UNITSTAT_COLDMINDAM = 54
UNITSTAT_COLDMAXDAM = 55
UNITSTAT_COLDLENGTH = 56
UNITSTAT_POISONMINDAM = 57
UNITSTAT_POISONMAXDAM = 58
UNITSTAT_POISONLENGTH = 59
UNITSTAT_DURABILITY = 72
UNITSTAT_MAXDURABILITY = 73
UNITSTAT_ITEM_ADDCLASSSKILLS = 83
UNITSTAT_UNSENTPARAM1 = 84
UNITSTAT_ITEM_ADDEXPERIENCE = 85
UNITSTAT_ITEM_HEALAFTERKILL = 86
UNITSTAT_ITEM_REDUCEDPRICES = 87
UNITSTAT_ITEM_SINGLESKILL = 107
UNITSTAT_ITEM_RESTINPEACE = 108
UNITSTAT_CURSE_RESISTANCE = 109
UNITSTAT_ITEM_ELEMSKILL = 126
UNITSTAT_ITEM_FREEZE = 134
UNITSTAT_ATTACK_VS_MONTYPE = 179
UNITSTAT_DAMAGE_VS_MONTYPE = 180
UNITSTAT_FADE = 181
UNITSTAT_ARMOR_OVERRIDE_PERCENT = 182
UNITSTAT_UNUSED183 = 183
UNITSTAT_UNUSED184 = 184
UNITSTAT_UNUSED185 = 185
UNITSTAT_UNUSED186 = 186
UNITSTAT_UNUSED187 = 187
UNITSTAT_ITEM_ADDSKILL_TAB = 188
UNITSTAT_UNUSED189 = 189
UNITSTAT_UNUSED190 = 190
UNITSTAT_UNUSED191 = 191
UNITSTAT_UNUSED192 = 192
UNITSTAT_UNUSED193 = 193
UNITSTAT_ITEM_NUMSOCKETS = 194
UNITSTAT_ITEM_SKILLONATTACK = 195
UNITSTAT_ITEM_SKILLONKILL = 196
UNITSTAT_ITEM_SKILLONDEATH = 197
UNITSTAT_ITEM_SKILLONHIT = 198
UNITSTAT_ITEM_SKILLONLEVELUP = 199
UNITSTAT_UNUSED200 = 200
UNITSTAT_ITEM_SKILLONGETHIT = 201
UNITSTAT_UNUSED202 = 202
UNITSTAT_UNUSED203 = 203
UNITSTAT_ITEM_CHARGED_SKILL = 204
UNITSTAT_UNUSED204 = 205
UNITSTAT_UNUSED205 = 206
UNITSTAT_UNUSED206 = 207
UNITSTAT_UNUSED207 = 208
UNITSTAT_UNUSED208 = 209
UNITSTAT_UNUSED209 = 210
UNITSTAT_UNUSED210 = 211
UNITSTAT_UNUSED211 = 212
UNITSTAT_UNUSED212 = 213
UNITSTAT_QUESTITEMDIFFICULTY = 356

MPQ_FILE_IMPLODE = 0x00000100
MPQ_FILE_COMPRESS = 0x00000200
MPQ_FILE_ENCRYPTED = 0x00010000
MPQ_FILE_FIX_KEY = 0x00020000
MPQ_FILE_SINGLE_UNIT = 0x01000000
MPQ_FILE_SECTOR_CRC = 0x04000000
MPQ_FILE_EXISTS = 0x80000000

MPQ_ORDER = ("patch_d2.mpq", "d2exp.mpq", "d2data.mpq")


class D2SParseError(ValueError):
    """Raised whenever a .d2s file or table cannot be parsed strictly."""


def _make_mpq_crypt_table():
    seed = 0x00100001
    table = [0] * 0x500
    for i in range(0x100):
        idx = i
        for _ in range(5):
            seed = (seed * 125 + 3) % 0x2AAAAB
            t1 = (seed & 0xFFFF) << 16
            seed = (seed * 125 + 3) % 0x2AAAAB
            t2 = seed & 0xFFFF
            table[idx] = t1 | t2
            idx += 0x100
    return table


_MPQ_CRYPT = _make_mpq_crypt_table()


def mpq_hash(text: str, hash_type: int) -> int:
    s1 = 0x7FED7FED
    s2 = 0xEEEEEEEE
    for ch in text.upper().replace("/", "\\").encode("ascii"):
        s1 = (_MPQ_CRYPT[(hash_type << 8) + ch] ^ ((s1 + s2) & 0xFFFFFFFF)) & 0xFFFFFFFF
        s2 = (ch + s1 + s2 + (s2 << 5) + 3) & 0xFFFFFFFF
    return s1


def mpq_decrypt(data: bytes, key: int) -> bytes:
    out = bytearray(data)
    s2 = 0xEEEEEEEE
    for off in range(0, len(out) & ~3, 4):
        s2 = (s2 + _MPQ_CRYPT[0x400 + (key & 0xFF)]) & 0xFFFFFFFF
        val = struct.unpack_from("<I", out, off)[0]
        val = (val ^ ((key + s2) & 0xFFFFFFFF)) & 0xFFFFFFFF
        key = ((((~key << 0x15) + 0x11111111) & 0xFFFFFFFF) | (key >> 0x0B)) & 0xFFFFFFFF
        s2 = (val + s2 + (s2 << 5) + 3) & 0xFFFFFFFF
        struct.pack_into("<I", out, off, val)
    return bytes(out)


# From here to blast_decompress: 3rdparty/blast/blast.c 1.2 rewritten in Python, so an altered version of it.
# Copyright (C) 2003, 2012 Mark Adler, zlib licence; the notice is in 3rdparty/blast/LICENSE.
def _blast_construct(rep: bytes):
    lengths = []
    for byte in rep:
        count = (byte >> 4) + 1
        length = byte & 0x0F
        lengths.extend([length] * count)
    counts = [0] * 14
    for length in lengths:
        counts[length] += 1
    offs = [0] * 14
    for length in range(1, 13):
        offs[length + 1] = offs[length] + counts[length]
    symbols = [0] * len(lengths)
    for sym, length in enumerate(lengths):
        if length != 0:
            symbols[offs[length]] = sym
            offs[length] += 1
    return counts, symbols


_BLAST_LIT = _blast_construct(bytes([
    11, 124, 8, 7, 28, 7, 188, 13, 76, 4, 10, 8, 12, 10, 12, 10, 8, 23, 8,
    9, 7, 6, 7, 8, 7, 6, 55, 8, 23, 24, 12, 11, 7, 9, 11, 12, 6, 7, 22, 5,
    7, 24, 6, 11, 9, 6, 7, 22, 7, 11, 38, 7, 9, 8, 25, 11, 8, 11, 9, 12,
    8, 12, 5, 38, 5, 38, 5, 11, 7, 5, 6, 21, 6, 10, 53, 8, 7, 24, 10, 27,
    44, 253, 253, 253, 252, 252, 252, 13, 12, 45, 12, 45, 12, 61, 12, 45,
    44, 173,
]))
_BLAST_LEN = _blast_construct(bytes([2, 35, 36, 53, 38, 23]))
_BLAST_DIST = _blast_construct(bytes([2, 20, 53, 230, 247, 151, 248]))
_BLAST_BASE = (3, 2, 4, 5, 6, 7, 8, 9, 10, 12, 16, 24, 40, 72, 136, 264)
_BLAST_EXTRA = (0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8)


def blast_decompress(data: bytes) -> bytes:
    """Decompresses a PKWARE DCL implode stream."""
    pos = 0
    bitbuf = 0
    bitcnt = 0
    n = len(data)

    def read_bits(need: int) -> int:
        nonlocal pos, bitbuf, bitcnt
        val = bitbuf
        while bitcnt < need:
            if pos >= n:
                raise D2SParseError("PKWARE DCL stream truncated")
            val |= data[pos] << bitcnt
            pos += 1
            bitcnt += 8
        bitbuf = val >> need
        bitcnt -= need
        return val & ((1 << need) - 1)

    def decode(table) -> int:
        nonlocal pos, bitbuf, bitcnt
        counts, symbols = table
        code = 0
        first = 0
        index = 0
        length = 1
        while length <= 13:
            if bitcnt == 0:
                if pos >= n:
                    raise D2SParseError("PKWARE DCL huffman stream truncated")
                bitbuf = data[pos]
                pos += 1
                bitcnt = 8
            code |= (bitbuf & 1) ^ 1
            bitbuf >>= 1
            bitcnt -= 1
            count = counts[length]
            if code < first + count:
                return symbols[index + (code - first)]
            index += count
            first = (first + count) << 1
            code <<= 1
            length += 1
        raise D2SParseError("PKWARE DCL invalid huffman code")

    lit = read_bits(8)
    if lit > 1:
        raise D2SParseError(f"PKWARE DCL invalid literal flag: {lit}")
    dict_bits = read_bits(8)
    if dict_bits < 4 or dict_bits > 6:
        raise D2SParseError(f"PKWARE DCL invalid dict size: {dict_bits}")

    out = bytearray()
    while True:
        if read_bits(1):
            sym = decode(_BLAST_LEN)
            length = _BLAST_BASE[sym] + read_bits(_BLAST_EXTRA[sym])
            if length == 519:
                break
            extra = 2 if length == 2 else dict_bits
            dist = (decode(_BLAST_DIST) << extra) + read_bits(extra) + 1
            if dist > len(out):
                raise D2SParseError("PKWARE DCL distance past start of output")
            for _ in range(length):
                out.append(out[-dist])
        else:
            out.append(decode(_BLAST_LIT) if lit else read_bits(8))
    return bytes(out)


def _decompress_mpq_sector(raw: bytes, expected_len: int, flags: int) -> bytes:
    if len(raw) == expected_len:
        return raw
    if flags & MPQ_FILE_IMPLODE:
        out = blast_decompress(raw)
        if len(out) != expected_len:
            raise D2SParseError(f"MPQ implode size mismatch: got {len(out)}, expected {expected_len}")
        return out
    if flags & MPQ_FILE_COMPRESS:
        if not raw:
            raise D2SParseError("Empty compressed MPQ sector")
        comp = raw[0]
        body = raw[1:]
        if comp == 0x08:
            out = blast_decompress(body)
        elif comp == 0x02:
            out = zlib.decompress(body)
        elif comp == 0x10:
            out = bz2.decompress(body)
        else:
            raise D2SParseError(f"Unsupported MPQ compression mask 0x{comp:02x}")
        if len(out) != expected_len:
            raise D2SParseError(f"MPQ sector size mismatch: got {len(out)}, expected {expected_len}")
        return out
    raise D2SParseError(f"MPQ sector length mismatch without compression: {len(raw)} != {expected_len}")


class MpqArchive:
    """Minimal MPQ v1 archive reader using only the Python standard library."""

    def __init__(self, path: pathlib.Path):
        self.path = pathlib.Path(path)
        self._fp = self.path.open("rb")
        hdr = self._fp.read(32)
        if len(hdr) < 32 or hdr[:4] != b"MPQ\x1a":
            self._fp.close()
            raise D2SParseError(f"Not a valid MPQ archive: {self.path}")
        (_, _, _, _, blk_shift, hash_off, blk_off, hash_cnt, blk_cnt) = struct.unpack("<4sIIHHIIII", hdr)
        self._sector_size = 512 << blk_shift
        self._hash_cnt = hash_cnt
        self._blk_cnt = blk_cnt
        self._fp.seek(hash_off)
        self._hash_table = mpq_decrypt(self._fp.read(hash_cnt * 16), mpq_hash("(hash table)", 3))
        self._fp.seek(blk_off)
        self._block_table = mpq_decrypt(self._fp.read(blk_cnt * 16), mpq_hash("(block table)", 3))

    def close(self):
        if self._fp:
            self._fp.close()
            self._fp = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def read_file(self, filename: str) -> bytes | None:
        h0 = mpq_hash(filename, 0) & (self._hash_cnt - 1)
        h1 = mpq_hash(filename, 1)
        h2 = mpq_hash(filename, 2)
        idx = h0
        blk_idx = None
        while True:
            a, b, _, bi = struct.unpack_from("<IIII", self._hash_table, idx * 16)
            if bi == 0xFFFFFFFF:
                return None
            if a == h1 and b == h2 and bi < self._blk_cnt:
                blk_idx = bi
                break
            idx = (idx + 1) & (self._hash_cnt - 1)
            if idx == h0:
                return None

        foff, csz, fsz, flags = struct.unpack_from("<IIII", self._block_table, blk_idx * 16)
        if not (flags & MPQ_FILE_EXISTS):
            return None
        if fsz == 0:
            return b""

        key = 0
        if flags & MPQ_FILE_ENCRYPTED:
            base = filename.replace("/", "\\").rsplit("\\", 1)[-1]
            key = mpq_hash(base, 3)
            if flags & MPQ_FILE_FIX_KEY:
                key = ((key + foff) ^ fsz) & 0xFFFFFFFF

        self._fp.seek(foff)
        raw = self._fp.read(csz)
        if len(raw) != csz:
            raise D2SParseError(f"Truncated MPQ entry {filename} in {self.path}")

        if flags & MPQ_FILE_SINGLE_UNIT:
            if flags & MPQ_FILE_ENCRYPTED:
                raw = mpq_decrypt(raw, key)
            if flags & (MPQ_FILE_IMPLODE | MPQ_FILE_COMPRESS):
                return _decompress_mpq_sector(raw, fsz, flags)
            return raw[:fsz]

        if not (flags & (MPQ_FILE_IMPLODE | MPQ_FILE_COMPRESS)):
            if flags & MPQ_FILE_ENCRYPTED:
                out = bytearray()
                n_sec = (fsz + self._sector_size - 1) // self._sector_size
                for s in range(n_sec):
                    chunk = raw[s * self._sector_size:(s + 1) * self._sector_size]
                    out.extend(mpq_decrypt(chunk, (key + s) & 0xFFFFFFFF))
                return bytes(out[:fsz])
            return raw[:fsz]

        n_sec = (fsz + self._sector_size - 1) // self._sector_size
        n_offs = n_sec + 1 + (1 if (flags & MPQ_FILE_SECTOR_CRC) else 0)
        off_bytes = raw[:n_offs * 4]
        if flags & MPQ_FILE_ENCRYPTED:
            off_bytes = mpq_decrypt(off_bytes, (key - 1) & 0xFFFFFFFF)
        offsets = struct.unpack_from(f"<{n_offs}I", off_bytes, 0)

        out = bytearray()
        for s in range(n_sec):
            start, end = offsets[s], offsets[s + 1]
            chunk = raw[start:end]
            if flags & MPQ_FILE_ENCRYPTED:
                chunk = mpq_decrypt(chunk, (key + s) & 0xFFFFFFFF)
            expected = min(self._sector_size, fsz - s * self._sector_size)
            out.extend(_decompress_mpq_sector(chunk, expected, flags))
        if len(out) != fsz:
            raise D2SParseError(f"MPQ file {filename} size mismatch: {len(out)} != {fsz}")
        return bytes(out)


@dataclass(frozen=True)
class StatCostRecord:
    stat_id: int
    csv_signed: bool
    csv_bits: int
    csv_param: int
    save_bits: tuple[int, int]
    save_add: tuple[int, int]
    save_param_bits: tuple[int, int]


@dataclass(frozen=True)
class ItemRecord:
    code: str
    w_type: int
    w_type2: int
    quest: int
    quest_diff_check: int
    stackable: bool


class GameTables:
    """Game data tables (itemstatcost, weapons, armor, misc, itemtypes) loaded from MPQ or .bin."""

    def __init__(self, stats: list[StatCostRecord], items_by_code: dict[str, ItemRecord], item_types: list[tuple[int, int]]):
        self.stats = stats
        self.items_by_code = items_by_code
        self.item_types = item_types
        self._ancestors = [self._compute_ancestors(i) for i in range(len(item_types))]

    def _compute_ancestors(self, type_id: int) -> frozenset[int]:
        if type_id <= 0 or type_id >= len(self.item_types):
            return frozenset()
        seen = set()
        stack = [type_id]
        while stack:
            cur = stack.pop()
            if cur in seen or cur <= 0 or cur >= len(self.item_types):
                continue
            seen.add(cur)
            eq1, eq2 = self.item_types[cur]
            if eq1 > 0:
                stack.append(eq1)
                if eq2 > 0:
                    stack.append(eq2)
        return frozenset(seen)

    def item_is_a(self, item: ItemRecord, target_type: int) -> bool:
        if target_type <= 0:
            return True
        if 0 <= item.w_type < len(self._ancestors) and target_type in self._ancestors[item.w_type]:
            return True
        if 0 < item.w_type2 < len(self._ancestors) and target_type in self._ancestors[item.w_type2]:
            return True
        return False

    def get_stat(self, stat_id: int) -> StatCostRecord:
        if stat_id < 0 or stat_id >= len(self.stats):
            raise D2SParseError(f"Unknown stat ID {stat_id} (table has {len(self.stats)} stats)")
        return self.stats[stat_id]

    def get_item(self, code: str) -> ItemRecord:
        rec = self.items_by_code.get(code)
        if rec is None:
            raise D2SParseError(f"Unknown item code {code!r}")
        return rec

    @classmethod
    def from_bins(cls, itemstatcost_bin: bytes, weapons_bin: bytes, armor_bin: bytes, misc_bin: bytes, itemtypes_bin: bytes) -> "GameTables":
        stats = _parse_itemstatcost_bin(itemstatcost_bin)
        items_by_code: dict[str, ItemRecord] = {}
        for raw in (weapons_bin, armor_bin, misc_bin):
            for rec in _parse_items_bin(raw):
                items_by_code[rec.code] = rec
        item_types = _parse_itemtypes_bin(itemtypes_bin)
        return cls(stats, items_by_code, item_types)

    @classmethod
    def from_data_dir(cls, data_dir: str | os.PathLike) -> "GameTables":
        root = pathlib.Path(data_dir)
        if not root.is_dir():
            raise D2SParseError(f"Game data directory not found: {root}")
        needed = ("itemstatcost.bin", "weapons.bin", "armor.bin", "misc.bin", "itemtypes.bin")
        blobs: dict[str, bytes] = {}
        loose = root / "data" / "global" / "excel"
        if loose.is_dir():
            lower_map = {p.name.lower(): p for p in loose.iterdir() if p.is_file()}
            for name in needed:
                if name in lower_map:
                    blobs[name] = lower_map[name].read_bytes()

        if len(blobs) < len(needed):
            mpq_files = {p.name.lower(): p for p in root.iterdir() if p.is_file() or p.is_symlink()}
            for mpq_name in MPQ_ORDER:
                mpq_path = mpq_files.get(mpq_name)
                if not mpq_path:
                    continue
                with MpqArchive(mpq_path) as arc:
                    for name in needed:
                        if name in blobs:
                            continue
                        content = arc.read_file(f"data\\global\\excel\\{name}")
                        if content is not None:
                            blobs[name] = content
                if len(blobs) == len(needed):
                    break

        missing = [n for n in needed if n not in blobs]
        if missing:
            raise D2SParseError(f"Missing excel .bin tables in {root}: {', '.join(missing)}")
        return cls.from_bins(
            blobs["itemstatcost.bin"],
            blobs["weapons.bin"],
            blobs["armor.bin"],
            blobs["misc.bin"],
            blobs["itemtypes.bin"],
        )


def _check_bin_table(raw: bytes, record_size: int, name: str) -> int:
    if len(raw) < 4:
        raise D2SParseError(f"{name} truncated")
    count = struct.unpack_from("<I", raw, 0)[0]
    expected = 4 + count * record_size
    if len(raw) != expected:
        raise D2SParseError(f"{name} size mismatch: {len(raw)} != {expected} ({count} * {record_size} + 4)")
    return count


def _parse_itemstatcost_bin(raw: bytes) -> list[StatCostRecord]:
    count = _check_bin_table(raw, 0x144, "itemstatcost.bin")
    out = []
    for i in range(count):
        base = 4 + i * 0x144
        stat_id = struct.unpack_from("<H", raw, base + 0x00)[0]
        flags_b1 = raw[base + 0x05]
        csv_bits = raw[base + 0x0A]
        csv_param = raw[base + 0x0B]
        save_bits0 = raw[base + 0x19]
        save_bits1 = raw[base + 0x1A]
        save_add0, save_add1, save_param0, save_param1 = struct.unpack_from("<4i", raw, base + 0x1C)
        out.append(StatCostRecord(
            stat_id=stat_id,
            csv_signed=bool(flags_b1 & 0x20),
            csv_bits=csv_bits,
            csv_param=csv_param,
            save_bits=(save_bits0, save_bits1),
            save_add=(save_add0, save_add1),
            save_param_bits=(save_param0, save_param1),
        ))
    return out


def _parse_items_bin(raw: bytes) -> list[ItemRecord]:
    count = _check_bin_table(raw, 0x1A8, "items.bin")
    out = []
    for i in range(count):
        base = 4 + i * 0x1A8
        code = raw[base + 0x80:base + 0x84].decode("latin1")
        w_type, w_type2 = struct.unpack_from("<hh", raw, base + 0x11E)
        quest = raw[base + 0x12A]
        quest_diff = struct.unpack_from("<b", raw, base + 0x12B)[0]
        stackable = bool(raw[base + 0x132])
        out.append(ItemRecord(code, w_type, w_type2, quest, quest_diff, stackable))
    return out


def _parse_itemtypes_bin(raw: bytes) -> list[tuple[int, int]]:
    count = _check_bin_table(raw, 0xE4, "itemtypes.bin")
    out = []
    for i in range(count):
        base = 4 + i * 0xE4
        eq1, eq2 = struct.unpack_from("<hh", raw, base + 0x04)
        out.append((eq1, eq2))
    return out


class BitReader:
    """LSB-first bit reader mirroring Fog::BitBuffer with strict bounds checking."""

    def __init__(self, data: bytes, offset: int = 0):
        self._data = data
        self._start = offset
        self._bit_pos = 0
        self._total_bits = (len(data) - offset) * 8
        self.read: list[int] = []  # every value so far, for those whose meaning depends on the place

    def read_bits(self, count: int) -> int:
        if count < 0 or self._bit_pos + count > self._total_bits:
            raise D2SParseError(f"BitReader out of bounds: need {count} bits at bit {self._bit_pos}/{self._total_bits}")
        val = 0
        shift = 0
        rem = count
        while rem > 0:
            byte_idx = self._start + (self._bit_pos >> 3)
            bit_off = self._bit_pos & 7
            take = min(rem, 8 - bit_off)
            chunk = (self._data[byte_idx] >> bit_off) & ((1 << take) - 1)
            val |= chunk << shift
            self._bit_pos += take
            shift += take
            rem -= take
        self.read.append(val)
        return val

    def next_byte_offset(self) -> int:
        return self._start + ((self._bit_pos + 7) >> 3)


def calc_checksum(data: bytes) -> int:
    """Computes the .d2s rotating checksum with bytes 12..16 treated as zero."""
    if len(data) < 16:
        raise D2SParseError("Save buffer shorter than 16 bytes")
    acc = 0
    for idx, b in enumerate(data):
        if 12 <= idx < 16:
            b = 0
        acc = (((acc << 1) | (acc >> 31)) + b) & 0xFFFFFFFF
    return acc


@dataclass
class ParsedItem:
    code: str
    fingerprint: int | None
    location: str
    is_compact: bool
    is_ear: bool
    anim_mode: int
    body_loc: int
    page: int
    quality: int
    used_sockets: int
    quantity: int | None = None
    ear_of: str | None = None
    socketed: list["ParsedItem"] = field(default_factory=list)
    traits: dict[str, object] = field(default_factory=dict)  # its properties by name, only for numbered items

    def properties(self) -> dict[str, object]:
        """All that can change while the number stays, except the place."""
        filled = tuple(it.code.strip() for it in self.socketed)
        return {"code": self.code.strip(), **self.traits, "quantity": self.quantity, "sockets filled": filled}

    @property
    def key(self) -> tuple[str, int | None]:
        code = self.code.strip()
        return (f"{code}:{self.ear_of}" if self.ear_of is not None else code, self.fingerprint)


@dataclass
class ParsedSave:
    name: str
    version: int
    status: int
    class_id: int
    level: int
    expansion: bool
    items: list[ParsedItem]
    corpse_items: list[ParsedItem]
    merc_items: list[ParsedItem]
    golem_item: ParsedItem | None
    size: int
    gold: int = 0

    def all_items(self, include_socketed: bool = True, locations: frozenset[str] | None = None) -> list[ParsedItem]:
        out: list[ParsedItem] = []

        def collect(item: ParsedItem, parent_loc: str | None = None):
            eff_loc = parent_loc if (parent_loc and item.location == "socketed") else item.location
            if locations is None or eff_loc in locations:
                out.append(item)
            if include_socketed:
                for child in item.socketed:
                    collect(child, eff_loc)

        for it in self.items:
            collect(it)
        for it in self.corpse_items:
            collect(it)
        for it in self.merc_items:
            collect(it)
        if self.golem_item is not None:
            collect(self.golem_item)
        return out


def _classify_location(anim_mode: int, page: int, section: str) -> str:
    if section == "mercenary":
        return "mercenary"
    if section == "corpse":
        return "corpse"
    if section == "golem":
        return "golem"
    if anim_mode == ANIM_EQUIPMENT:
        return "body"
    if anim_mode == ANIM_BELT:
        return "belt"
    if anim_mode == ANIM_CURSOR:
        return "cursor"
    if anim_mode == ANIM_IN_ITEM:
        return "socketed"
    if anim_mode == ANIM_CONTAINER:
        if page == INVPAGE_INVENTORY:
            return "inventory"
        if page == INVPAGE_CUBE:
            return "cube"
        if page == INVPAGE_STASH:
            return "stash"
        return f"container_{page}"
    return f"mode_{anim_mode}"


def _read_single_stat(br: BitReader, tables: GameTables, stat_id: int, file_version: int, stat_idx: int):
    rec = tables.get_stat(stat_id)
    save_param_bits = rec.save_param_bits[stat_idx]
    save_bits = rec.save_bits[stat_idx]
    if stat_id == 23 and file_version <= 0x59:
        save_bits = 5
    elif stat_id == 24 and file_version <= 0x59:
        save_bits = 6
    elif stat_id == 74 and file_version <= 0x59:
        save_bits = 5
    elif stat_id == 79 and file_version <= 0x59:
        save_bits = 8
    elif stat_id == 80 and file_version <= 0x59:
        save_bits = 7
    elif stat_id in (93, 96, 99, 102, 105) and file_version <= 0x57:
        save_bits = 6
    if save_param_bits > 0:
        br.read_bits(save_param_bits)
    br.read_bits(save_bits)


def _read_stat_list(br: BitReader, tables: GameTables, file_version: int, stat_idx: int) -> list[tuple[int, ...]]:
    """Each property as its number and its raw values."""
    last_stat = -1
    starts: list[int] = []
    while True:
        starts.append(len(br.read))
        stat_id = br.read_bits(9)
        if stat_id == 0x1FF:
            return [tuple(br.read[a:b]) for a, b in zip(starts, starts[1:])]
        if stat_id == UNITSTAT_STRENGTH and last_stat == UNITSTAT_STRENGTH:
            raise D2SParseError("Duplicate consecutive strength stat")
        last_stat = stat_id
        rec = tables.get_stat(stat_id)

        if stat_id in (UNITSTAT_STRENGTH, UNITSTAT_DEXTERITY):
            br.read_bits(rec.save_bits[stat_idx])
        elif stat_id == UNITSTAT_VITALITY:
            br.read_bits(rec.save_bits[stat_idx])
            if file_version <= 0x55:
                br.read_bits(tables.get_stat(UNITSTAT_MAXHP).save_bits[stat_idx])
        elif stat_id == UNITSTAT_ENERGY:
            br.read_bits(rec.save_bits[stat_idx])
            if file_version <= 0x55:
                br.read_bits(tables.get_stat(UNITSTAT_MAXMANA).save_bits[stat_idx])
        elif stat_id == UNITSTAT_ITEM_MAXDAMAGE_PERCENT:
            br.read_bits(rec.save_bits[stat_idx])
            br.read_bits(tables.get_stat(UNITSTAT_ITEM_MINDAMAGE_PERCENT).save_bits[stat_idx])
        elif stat_id == UNITSTAT_FIREMINDAM:
            br.read_bits(6 if file_version <= 0x51 else rec.save_bits[stat_idx])
            max_rec = tables.get_stat(UNITSTAT_FIREMAXDAM)
            br.read_bits(7 if file_version <= 0x51 else max_rec.save_bits[stat_idx])
        elif stat_id == UNITSTAT_LIGHTMINDAM:
            br.read_bits(rec.save_bits[stat_idx])
            max_rec = tables.get_stat(UNITSTAT_LIGHTMAXDAM)
            br.read_bits(7 if file_version <= 0x51 else max_rec.save_bits[stat_idx])
        elif stat_id == UNITSTAT_MAGICMINDAM:
            br.read_bits(rec.save_bits[stat_idx])
            br.read_bits(tables.get_stat(UNITSTAT_MAGICMAXDAM).save_bits[stat_idx])
        elif stat_id == UNITSTAT_COLDMINDAM:
            br.read_bits(rec.save_bits[stat_idx])
            max_rec = tables.get_stat(UNITSTAT_COLDMAXDAM)
            br.read_bits(7 if file_version <= 0x51 else max_rec.save_bits[stat_idx])
            br.read_bits(tables.get_stat(UNITSTAT_COLDLENGTH).save_bits[stat_idx])
        elif stat_id == UNITSTAT_POISONMINDAM:
            br.read_bits(7 if file_version <= 0x51 else rec.save_bits[stat_idx])
            max_rec = tables.get_stat(UNITSTAT_POISONMAXDAM)
            br.read_bits(8 if file_version <= 0x51 else max_rec.save_bits[stat_idx])
            br.read_bits(tables.get_stat(UNITSTAT_POISONLENGTH).save_bits[stat_idx])
        elif stat_id == UNITSTAT_ITEM_FREEZE and file_version <= 0x59:
            br.read_bits(16)
        elif stat_id in (
            UNITSTAT_ITEM_ADDCLASSSKILLS, UNITSTAT_UNSENTPARAM1, UNITSTAT_ITEM_ADDEXPERIENCE,
            UNITSTAT_ITEM_HEALAFTERKILL, UNITSTAT_ITEM_REDUCEDPRICES,
            UNITSTAT_ATTACK_VS_MONTYPE, UNITSTAT_DAMAGE_VS_MONTYPE,
        ) and file_version <= 0x5C:
            br.read_bits(3)
        elif stat_id in (
            UNITSTAT_ITEM_ADDSKILL_TAB, UNITSTAT_UNUSED189, UNITSTAT_UNUSED190,
            UNITSTAT_UNUSED191, UNITSTAT_UNUSED192, UNITSTAT_UNUSED193,
        ) and file_version <= 0x5C:
            br.read_bits(10)
        elif stat_id == UNITSTAT_ITEM_ELEMSKILL and file_version <= 0x5C:
            br.read_bits(4)
        elif stat_id in (
            UNITSTAT_ITEM_SINGLESKILL, UNITSTAT_ITEM_RESTINPEACE, UNITSTAT_CURSE_RESISTANCE,
            UNITSTAT_FADE, UNITSTAT_ARMOR_OVERRIDE_PERCENT, UNITSTAT_UNUSED183,
            UNITSTAT_UNUSED184, UNITSTAT_UNUSED185, UNITSTAT_UNUSED186, UNITSTAT_UNUSED187,
        ) and file_version <= 0x5C:
            br.read_bits(14)
        elif stat_id in (
            UNITSTAT_ITEM_SKILLONATTACK, UNITSTAT_ITEM_SKILLONKILL, UNITSTAT_ITEM_SKILLONDEATH,
            UNITSTAT_ITEM_SKILLONHIT, UNITSTAT_ITEM_SKILLONLEVELUP, UNITSTAT_UNUSED200,
            UNITSTAT_ITEM_SKILLONGETHIT, UNITSTAT_UNUSED202, UNITSTAT_UNUSED203,
        ) and file_version <= 0x5C:
            br.read_bits(21)
        elif stat_id in (
            UNITSTAT_ITEM_CHARGED_SKILL, UNITSTAT_UNUSED204, UNITSTAT_UNUSED205,
            UNITSTAT_UNUSED206, UNITSTAT_UNUSED207, UNITSTAT_UNUSED208,
            UNITSTAT_UNUSED209, UNITSTAT_UNUSED210, UNITSTAT_UNUSED211, UNITSTAT_UNUSED212,
        ) and file_version <= 0x5C:
            br.read_bits(29 if file_version <= 0x49 else 30)
        else:
            _read_single_stat(br, tables, stat_id, file_version, stat_idx)


def _read_7bit_cstr(br: BitReader) -> str:
    chars = []
    while True:
        ch = br.read_bits(7)
        if ch == 0:
            break
        chars.append(chr(ch))
        if len(chars) > 64:
            raise D2SParseError("Unterminated 7-bit string in item")
    return "".join(chars)


def _parse_one_item(data: bytes, offset: int, tables: GameTables, file_version: int, section: str) -> tuple[ParsedItem, int]:
    br = BitReader(data, offset)
    magic = br.read_bits(16)
    if magic != 0x4D4A:
        raise D2SParseError(f"Expected item magic 'JM' at offset 0x{offset:x}, got 0x{magic:04x}")
    flags = br.read_bits(32)
    is_crude = bool(flags & ITEMFLAG_CRUDE)
    is_compact = bool(flags & ITEMFLAG_COMPACT)
    is_ear = bool(flags & ITEMFLAG_BODYPART)
    is_socketed = bool(flags & ITEMFLAG_SOCKETED)
    is_playername = bool(flags & ITEMFLAG_PLAYERNAME)
    is_runeword = bool(flags & ITEMFLAG_RUNEWORD)

    _item_ver = br.read_bits(10)
    anim_mode = br.read_bits(3)
    if anim_mode in (ANIM_GROUND, ANIM_DROPPED):
        br.read_bits(16)
        br.read_bits(16)
        body_loc = 0
        page = -1
    else:
        body_loc = br.read_bits(4)
        br.read_bits(4)
        br.read_bits(4)
        page = br.read_bits(3) - 1

    loc = _classify_location(anim_mode, page, section)

    quantity = None
    ear_of = None
    if is_compact:
        if is_ear:
            ear_class, ear_level = br.read_bits(3), br.read_bits(7)
            ear_of = f"{_read_7bit_cstr(br)}/{ear_class}/{ear_level}"
            code = "ear "
            item_rec = tables.get_item(code)
        else:
            dw_code = br.read_bits(32)
            code = struct.pack("<I", dw_code).decode("latin1")
            item_rec = tables.get_item(code)
            if tables.item_is_a(item_rec, ITEMTYPE_GOLD):
                quantity = br.read_bits(32 if br.read_bits(1) else 12)
        if file_version > 0x5C and item_rec.quest and item_rec.quest_diff_check:
            br.read_bits(tables.get_stat(UNITSTAT_QUESTITEMDIFFICULTY).save_bits[0])
        if file_version > 0x56 and br.read_bits(1):
            br.read_bits(32)
            br.read_bits(32)
            if file_version > 0x5D:
                br.read_bits(32)
        item = ParsedItem(
            code=code,
            fingerprint=None,
            location=loc,
            is_compact=True,
            is_ear=is_ear,
            anim_mode=anim_mode,
            body_loc=body_loc,
            page=page,
            quality=QUALITY_NORMAL,
            used_sockets=0,
            quantity=quantity,
            ear_of=ear_of,
        )
        return item, br.next_byte_offset()

    dw_code = br.read_bits(32)
    code = struct.pack("<I", dw_code).decode("latin1")
    item_rec = tables.get_item(code)

    if is_crude:
        item = ParsedItem(
            code=code,
            fingerprint=None,
            location=loc,
            is_compact=False,
            is_ear=is_ear,
            anim_mode=anim_mode,
            body_loc=body_loc,
            page=page,
            quality=QUALITY_LOW,
            used_sockets=0,
        )
        return item, br.next_byte_offset()

    used_sockets = br.read_bits(3)
    fingerprint = br.read_bits(32)
    traits: dict[str, object] = {name: bool(flags & bit) for name, bit in FLAG_TRAITS.items()}
    traits["item level"] = br.read_bits(7)
    traits["quality"] = quality = br.read_bits(4)

    if br.read_bits(1):
        br.read_bits(3)
    if br.read_bits(1):
        br.read_bits(11)

    start = len(br.read)
    if quality in (QUALITY_LOW, QUALITY_SUPERIOR):
        br.read_bits(3)
    elif quality == QUALITY_NORMAL:
        if tables.item_is_a(item_rec, ITEMTYPE_CHARM):
            br.read_bits(1)
            br.read_bits(11)
        if tables.item_is_a(item_rec, ITEMTYPE_BODY_PART) and not tables.item_is_a(item_rec, ITEMTYPE_PLAYER_BODY_PART):
            br.read_bits(10)
        if tables.item_is_a(item_rec, ITEMTYPE_SCROLL) or tables.item_is_a(item_rec, ITEMTYPE_BOOK):
            br.read_bits(5)
    elif quality in (QUALITY_RARE, QUALITY_CRAFTED):
        br.read_bits(8)
        br.read_bits(8)
        for _ in range(3):
            if br.read_bits(1):
                br.read_bits(11)
            if br.read_bits(1):
                br.read_bits(11)
    elif quality == QUALITY_TAMPERED:
        br.read_bits(8)
        br.read_bits(8)
    elif quality == QUALITY_MAGIC:
        br.read_bits(11)
        br.read_bits(11)
    elif quality == QUALITY_UNIQUE:
        br.read_bits(12)
    elif quality == QUALITY_SET:
        br.read_bits(12)
    else:
        raise D2SParseError(f"Invalid item quality {quality} on {code!r} at offset 0x{offset:x}")

    traits["affixes"] = tuple(br.read[start:])

    if is_runeword:
        traits["runeword"] = br.read_bits(16)
    if is_ear:
        ear_class, ear_level = br.read_bits(3), br.read_bits(7)
        ear_of = f"{_read_7bit_cstr(br)}/{ear_class}/{ear_level}"
    elif is_playername:
        traits["name on it"] = _read_7bit_cstr(br)

    if file_version > 0x56 and br.read_bits(1):
        br.read_bits(32)
        br.read_bits(32)
        if file_version > 0x5D:
            br.read_bits(32)

    stat_idx = 1 if file_version < 0x5D else 0
    if tables.item_is_a(item_rec, ITEMTYPE_ANY_ARMOR):
        traits["defense"] = br.read_bits(tables.get_stat(UNITSTAT_ARMORCLASS).save_bits[stat_idx])
        md = tables.get_stat(UNITSTAT_MAXDURABILITY)
        max_dur = traits["max durability"] = br.read_bits(md.save_bits[stat_idx]) - md.save_add[stat_idx]
        if max_dur != 0:
            dur = tables.get_stat(UNITSTAT_DURABILITY)
            traits["durability"] = br.read_bits(8 if file_version <= 0x5F else dur.save_bits[stat_idx])
    elif tables.item_is_a(item_rec, ITEMTYPE_WEAPON):
        md = tables.get_stat(UNITSTAT_MAXDURABILITY)
        max_dur = traits["max durability"] = br.read_bits(md.save_bits[stat_idx]) - md.save_add[stat_idx]
        if max_dur != 0:
            dur = tables.get_stat(UNITSTAT_DURABILITY)
            traits["durability"] = br.read_bits(8 if file_version <= 0x5F else dur.save_bits[stat_idx])
    elif tables.item_is_a(item_rec, ITEMTYPE_GOLD):
        quantity = br.read_bits(32 if br.read_bits(1) else 12)

    if item_rec.stackable:
        quantity = br.read_bits(8 if file_version <= 0x50 else 9)

    if is_socketed:
        traits["sockets"] = br.read_bits(tables.get_stat(UNITSTAT_ITEM_NUMSOCKETS).save_bits[stat_idx])

    n_stat_lists = 0
    set_mask = 0
    if file_version > 0x54 and quality == QUALITY_SET:
        n_stat_lists = 5
        set_mask = br.read_bits(5)
    if is_runeword:
        n_stat_lists += 1

    stats: list[tuple[int, ...]] = []
    for idx in range(-1, n_stat_lists):
        if idx < 0 or (is_runeword and idx == n_stat_lists - 1) or (set_mask & (1 << idx)):
            stats += _read_stat_list(br, tables, file_version, stat_idx)
    # A charged skill's last value is what is left, with the most there can be above it.
    charged = [st for st in stats if st[0] == UNITSTAT_ITEM_CHARGED_SKILL and file_version > 0x5C]
    traits["charges"] = tuple(st[-1] & 0xFF for st in charged)
    traits["stats"] = tuple((*st[:-1], st[-1] >> 8) if st in charged else st for st in stats)

    item = ParsedItem(
        code=code,
        fingerprint=fingerprint,
        location=loc,
        is_compact=False,
        is_ear=is_ear,
        anim_mode=anim_mode,
        body_loc=body_loc,
        page=page,
        quality=quality,
        used_sockets=used_sockets,
        quantity=quantity,
        ear_of=ear_of,
        traits=traits,
    )
    return item, br.next_byte_offset()


def _parse_item_list(data: bytes, offset: int, tables: GameTables, file_version: int, section: str) -> tuple[list[ParsedItem], int]:
    if offset + 4 > len(data):
        raise D2SParseError(f"Truncated item list header at 0x{offset:x}")
    magic, count = struct.unpack_from("<HH", data, offset)
    if magic != 0x4D4A:
        raise D2SParseError(f"Expected item list 'JM' at 0x{offset:x}, got 0x{magic:04x}")
    pos = offset + 4
    items: list[ParsedItem] = []
    for _ in range(count):
        item, pos = _parse_one_item(data, pos, tables, file_version, section)
        for _ in range(item.used_sockets):
            child, pos = _parse_one_item(data, pos, tables, file_version, section)
            item.socketed.append(child)
        items.append(item)
    return items, pos


def parse_d2s(data: bytes, tables: GameTables) -> ParsedSave:
    """Strictly parses a .d2s byte buffer to its exact last byte."""
    if len(data) < 0x14F:
        raise D2SParseError(f"File too short for header: {len(data)} < 335")
    magic, version, file_size, stored_csum = struct.unpack_from("<4I", data, 0)
    if magic != 0xAA55AA55:
        raise D2SParseError(f"Bad .d2s magic 0x{magic:08x}")
    if version < 0x5C or version > 0x60:
        raise D2SParseError(f"Unsupported .d2s version 0x{version:x}")
    if file_size != len(data):
        raise D2SParseError(f"Header file size {file_size} != actual {len(data)}")
    expected_csum = calc_checksum(data)
    if stored_csum != expected_csum:
        raise D2SParseError(f"Bad .d2s checksum 0x{stored_csum:08x} (expected 0x{expected_csum:08x})")

    name = data[0x14:0x24].split(b"\0", 1)[0].decode("latin1")
    status, class_id, const16, max_skills, level = struct.unpack_from("<IBBBB", data, 0x24)
    expansion = bool(status & 0x20)
    merc_flags, merc_seed, merc_name, merc_hire_id, merc_exp = struct.unpack_from("<IIHHI", data, 0xAF)
    has_merc = bool(merc_exp or merc_seed or merc_name)

    pos = 0x14F
    if (status & 1) and pos == len(data):
        return ParsedSave(name, version, status, class_id, level, expansion, [], [], [], None, len(data))

    if pos + 0x12A > len(data):
        raise D2SParseError("Truncated quests section")
    q_magic, q_ver = struct.unpack_from("<II", data, pos)
    if q_magic != 0x216F6F57 or q_ver != 6:
        raise D2SParseError(f"Bad quests header at 0x{pos:x}")
    pos += 0x12A

    if pos + 0x50 > len(data):
        raise D2SParseError("Truncated waypoints section")
    if struct.unpack_from("<H", data, pos)[0] != 0x5357:
        raise D2SParseError(f"Bad waypoints magic at 0x{pos:x}")
    pos += 0x50

    if pos + 0x34 > len(data):
        raise D2SParseError("Truncated NPC intro section")
    if struct.unpack_from("<H", data, pos)[0] != 0x7701:
        raise D2SParseError(f"Bad NPC intro magic at 0x{pos:x}")
    pos += 0x34

    if pos + 2 > len(data) or struct.unpack_from("<H", data, pos)[0] != 0x6667:
        raise D2SParseError(f"Bad stats magic at 0x{pos:x}")
    pos += 2
    gold = 0
    if version > 0x5E:
        br = BitReader(data, pos)
        while True:
            stat_id = br.read_bits(9)
            if stat_id == 0x1FF:
                break
            rec = tables.get_stat(stat_id)
            if rec.csv_bits <= 0:
                raise D2SParseError(f"Character stat {stat_id} has csvbits=0")
            if rec.csv_param > 0:
                br.read_bits(rec.csv_param)
            value = br.read_bits(rec.csv_bits)
            if stat_id in (UNITSTAT_GOLD, UNITSTAT_GOLDBANK):
                gold += value
        pos = br.next_byte_offset()
    else:
        mask_bytes = (const16 + 7) // 8
        if pos + mask_bytes > len(data):
            raise D2SParseError("Truncated legacy stats bitmask")
        mask = data[pos:pos + mask_bytes]
        pos += mask_bytes
        set_bits = sum(bin(b).count("1") for b in mask)
        if pos + 4 * set_bits > len(data):
            raise D2SParseError("Truncated legacy stats values")
        slot = 0
        for stat_id in range(len(mask) * 8):
            if mask[stat_id >> 3] >> (stat_id & 7) & 1:
                if stat_id in (UNITSTAT_GOLD, UNITSTAT_GOLDBANK):
                    gold += struct.unpack_from("<I", data, pos + 4 * slot)[0]
                slot += 1
        pos += 4 * set_bits

    if pos + 2 + max_skills > len(data):
        raise D2SParseError("Truncated skills section")
    if struct.unpack_from("<H", data, pos)[0] != 0x6669:
        raise D2SParseError(f"Bad skills magic at 0x{pos:x}")
    pos += 2 + max_skills

    items, pos = _parse_item_list(data, pos, tables, version, "player")

    if pos + 4 > len(data):
        raise D2SParseError("Truncated corpse section")
    c_magic, corpse_count = struct.unpack_from("<HH", data, pos)
    if c_magic != 0x4D4A or corpse_count > 1:
        raise D2SParseError(f"Bad corpse header at 0x{pos:x}: magic=0x{c_magic:04x} count={corpse_count}")
    pos += 4
    corpse_items: list[ParsedItem] = []
    if corpse_count == 1:
        if pos + 12 > len(data):
            raise D2SParseError("Truncated corpse position header")
        pos += 12
        corpse_items, pos = _parse_item_list(data, pos, tables, version, "corpse")

    merc_items: list[ParsedItem] = []
    golem_item: ParsedItem | None = None
    if expansion:
        if pos + 2 > len(data) or struct.unpack_from("<H", data, pos)[0] != 0x666A:
            raise D2SParseError(f"Bad merc section magic at 0x{pos:x}")
        pos += 2
        if has_merc:
            merc_items, pos = _parse_item_list(data, pos, tables, version, "mercenary")

        if pos + 3 > len(data) or struct.unpack_from("<H", data, pos)[0] != 0x666B:
            raise D2SParseError(f"Bad golem section magic at 0x{pos:x}")
        pos += 2
        has_golem = data[pos]
        pos += 1
        if has_golem:
            golem_item, pos = _parse_one_item(data, pos, tables, version, "golem")
            for _ in range(golem_item.used_sockets):
                child, pos = _parse_one_item(data, pos, tables, version, "golem")
                golem_item.socketed.append(child)

    if pos != len(data):
        raise D2SParseError(f"Trailing bytes after parse: stopped at {pos}, file length {len(data)}")

    return ParsedSave(
        name=name,
        version=version,
        status=status,
        class_id=class_id,
        level=level,
        expansion=expansion,
        items=items,
        corpse_items=corpse_items,
        merc_items=merc_items,
        golem_item=golem_item,
        size=len(data),
        gold=gold,
    )


def read_d2s(path: str | os.PathLike, tables: GameTables) -> ParsedSave:
    return parse_d2s(pathlib.Path(path).read_bytes(), tables)


def item_multiset(parsed: ParsedSave, locations: frozenset[str] | None = None) -> Counter[tuple[str, int | None]]:
    """Counts items by (code, 32-bit fingerprint or None), everywhere in the file unless locations are named."""
    return Counter(it.key for it in parsed.all_items(include_socketed=True, locations=locations))


def items_by_location(parsed: ParsedSave) -> dict[str, Counter[tuple[str, int | None]]]:
    """Returns per-location item multisets."""
    by_loc: dict[str, Counter[tuple[str, int | None]]] = {}

    def add(item: ParsedItem, parent_loc: str | None = None):
        loc = parent_loc if (parent_loc and item.location == "socketed") else item.location
        by_loc.setdefault(loc, Counter())[item.key] += 1
        for child in item.socketed:
            add(child, loc)

    for it in parsed.items:
        add(it)
    for it in parsed.corpse_items:
        add(it)
    for it in parsed.merc_items:
        add(it)
    if parsed.golem_item is not None:
        add(parsed.golem_item)
    return by_loc


def _to_counter(val: ParsedSave | Counter[tuple[str, int | None]]) -> Counter[tuple[str, int | None]]:
    if isinstance(val, ParsedSave):
        return item_multiset(val)
    return Counter(val)


def amounts(parsed: ParsedSave) -> Counter[str]:
    """Adds up what the item count can't see: units in stacks by item code, and the character's gold."""
    out: Counter[str] = Counter({"character gold": parsed.gold})
    for it in parsed.all_items():
        if it.quantity is not None:
            out[it.code.strip()] += it.quantity
    return out


def _is_normal(what: dict[str, list]) -> bool:
    """Whether play itself makes this change: wear and repair, use, identifying, filling sockets and so ending a rune word."""
    usual = {"durability", "broken", "charges", "quantity", "identified", "sockets filled"}
    before, after = what.get("sockets filled", [(), ()])
    if len(after) > len(before) and "runeword" in what:
        usual |= {"runeword", "stats"}
    return what.keys() <= usual and after[: len(before)] == before and what.get("identified") != [True, False]


def _changes(before: dict[str, ParsedSave], after: dict[str, ParsedSave]) -> list[dict]:
    """Items that kept their number but not all their properties, each with the player who has it afterwards."""
    sides: list[dict[int, list]] = [{}, {}]
    for side, saves in zip(sides, (before, after)):
        for player in sorted(saves):
            for it in saves[player].all_items():
                if it.fingerprint is not None:
                    side.setdefault(it.fingerprint, []).append((it.properties(), player, it.key))
    out = []
    for number, olds in sorted(sides[0].items()):
        news = list(sides[1].get(number, []))
        left = []
        for old in olds:
            same = next((n for n in news if n[0] == old[0]), None)
            news.remove(same) if same else left.append(old)
        left.sort(key=lambda old: old[2])
        news.sort(key=lambda new: new[2])
        for (old, _, _), (new, player, key) in zip(left, news):
            what = {k: [old.get(k), new.get(k)] for k in {**old, **new} if old.get(k) != new.get(k)}
            out.append({"item": key, "player": player, "what": what, "normal": _is_normal(what)})
    return out


def compare_players(
    before: dict[str, ParsedSave | Counter[tuple[str, int | None]]],
    after: dict[str, ParsedSave | Counter[tuple[str, int | None]]],
) -> dict:
    """Compares item multisets across players: reports lost, doubled, moved and changed items.

    "changed" (only for ParsedSave input) names the properties that differ under the same number. "normal" is what
    play does to an item; any other change is a fault. An item that got another code is changed, not lost and doubled.

    "amounts" lists stacks and gold whose total over all players changed (only for ParsedSave input).
    Items without a number are told apart by code only: one lost and another doubled reads as moved.
    "ambiguous" lists numbered items that existed more than once beforehand, where the same holds.
    """
    if not before or set(before) != set(after):
        raise ValueError(f"before and after must name the same players: {sorted(before)} / {sorted(after)}")
    players = sorted(before)
    b_map = {p: _to_counter(before[p]) for p in players}
    a_map = {p: _to_counter(after[p]) for p in players}

    changes = []
    if all(isinstance(v, ParsedSave) for side in (before, after) for v in side.values()):
        changes = _changes(before, after)
    for change in changes:
        if "code" in change["what"]:  # counted under the new code on both sides
            old = (change["what"]["code"][0], change["item"][1])
            holder = next(p for p in players if b_map[p][old])
            b_map[holder][old] -= 1
            b_map[holder][change["item"]] += 1

    all_keys = sorted(
        set().union(*(c.keys() for c in b_map.values()), *(c.keys() for c in a_map.values())),
        key=lambda k: (k[0], -1 if k[1] is None else k[1]),
    )

    lost: list[dict] = []
    doubled: list[dict] = []
    moved: list[dict] = []

    for key in all_keys:
        donors: list[list] = []
        receivers: list[list] = []
        for p in players:
            delta = a_map[p][key] - b_map[p][key]
            if delta < 0:
                donors.append([p, -delta])
            elif delta > 0:
                receivers.append([p, delta])

        di = 0
        ri = 0
        while di < len(donors) and ri < len(receivers):
            qty = min(donors[di][1], receivers[ri][1])
            moved.append({"item": key, "from": donors[di][0], "to": receivers[ri][0], "count": qty})
            donors[di][1] -= qty
            receivers[ri][1] -= qty
            if donors[di][1] == 0:
                di += 1
            if receivers[ri][1] == 0:
                ri += 1

        while di < len(donors):
            lost.append({"item": key, "player": donors[di][0], "count": donors[di][1]})
            di += 1
        while ri < len(receivers):
            doubled.append({"item": key, "player": receivers[ri][0], "count": receivers[ri][1]})
            ri += 1

    totals = [
        sum((amounts(v) for v in side.values() if isinstance(v, ParsedSave)), Counter())
        for side in (before, after)
    ]
    sums = [
        {"what": k, "before": totals[0][k], "after": totals[1][k]}
        for k in sorted(totals[0].keys() | totals[1].keys())
        if totals[0][k] != totals[1][k]
    ]
    ambiguous = [k for k in all_keys if k[1] is not None and sum(c[k] for c in b_map.values()) > 1]
    return {
        "ok": not lost and not doubled and not sums and all(c["normal"] for c in changes),
        "lost": lost,
        "doubled": doubled,
        "moved": moved,
        "changed": changes,
        "amounts": sums,
        "ambiguous": ambiguous,
    }


def _main(argv: list[str]) -> int:
    if len(argv) < 3:
        print("usage: items.py <data_dir> <save.d2s> [...]", file=sys.stderr)
        return 2
    tables = GameTables.from_data_dir(argv[1])
    for path_str in argv[2:]:
        parsed = read_d2s(path_str, tables)
        ms = item_multiset(parsed)
        print(f"{path_str}: {parsed.name} lvl={parsed.level} bytes={parsed.size} items={sum(ms.values())} distinct={len(ms)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv))
