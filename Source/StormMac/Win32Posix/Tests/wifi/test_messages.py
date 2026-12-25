#!/usr/bin/env python3
"""Tests for the message table: counting, busiest windows, test steps, and the places in the source."""

import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import messages
from relay import Connection, Message


def _connection(*sent, role=0x68):
    conn = Connection(1, "127.0.0.1:1", 0.0)
    conn.messages = [Message(0.0, "C", bytes([role]) + bytes(36), "admitted")]
    conn.messages += [Message(t, way, data, state) for t, way, data, state in sent]
    return conn


class TestBusiest(unittest.TestCase):
    def test_window_slides_and_leaves_out_its_end(self):
        times = [0.75, 1.0, 1.25, 1.75, 2.0, 7.0]
        self.assertEqual(messages.busiest(times, 1.0), 3)  # by whole seconds it would be three too, but not the next
        self.assertEqual(messages.busiest([0.75, 1.0, 1.25], 1.0), 3)
        self.assertEqual(messages.busiest(times, 10.0), 6)
        self.assertEqual(messages.busiest([], 1.0), 0)

    def test_weights(self):
        self.assertEqual(messages.busiest([0.0, 0.5, 3.0], 1.0, [10, 20, 25]), 30)


class TestTable(unittest.TestCase):
    def test_counts_by_number_state_and_way(self):
        table = messages.Table()
        table.add("d2 one", _connection((1, "C", b"\x6d" + bytes(12), "joining"), (2, "C", b"\x6d" + bytes(12), "playing"),
                                       (2, "S", b"\x8f" + bytes(32), "playing")))
        table.add("d2 two", _connection((1, "C", b"\x6d" + bytes(12), "playing")))
        seen = table.seen["C", 0x6D, "playing"]
        self.assertEqual((seen.count, seen.sizes, sorted(seen.scenes)), (2, {13}, ["d2 one", "d2 two"]))
        self.assertEqual(table.seen["C", 0x6D, "joining"].count, 1)
        self.assertEqual(table.seen["S", 0x8F, "playing"].count, 1)
        self.assertNotIn(("S", 0x6D, "playing"), table.seen)

    def test_rates_are_per_connection(self):
        table = messages.Table()
        for _ in range(2):
            table.add("d2 one", _connection(*[(5 + i / 10, "C", b"\x01" + bytes(4), "playing") for i in range(3)]))
        self.assertEqual(table.seen["C", 1, "playing"].peak, {1: 3, 10: 3})

    def test_test_steps_are_counted_but_give_no_rate(self):
        table = messages.Table()
        sent = [(t, "C", b"\x01" + bytes(4), "playing") for t in (5.0, 5.1, 5.2, 9.0)]
        table.add("d2 one", _connection(*sent), steps=[(4.9, 5.15)])
        seen = table.seen["C", 1, "playing"]
        self.assertEqual((seen.count, seen.in_steps, seen.peak), (4, 2, {1: 1, 10: 2}))

    def test_without_rates(self):
        table = messages.Table()
        table.add("d2 one", _connection((5, "C", b"\x01" + bytes(4), "playing")), rates=False)
        self.assertEqual(table.seen["C", 1, "playing"].peak, {1: 0, 10: 0})
        self.assertEqual(table.totals, {})

    def test_kinds_inside_a_number(self):
        table = messages.Table()
        table.add("d2 one", _connection((5, "C", b"\x4f\x02" + bytes(5), "playing"), (6, "C", b"\x5e\x07" + bytes(4), "playing")))
        self.assertEqual({k: s.count for k, s in table.kinds.items()}, {(0x4F, 2): 1, (0x5E, 7): 1})


class TestPlaces(unittest.TestCase):
    def test_reads_numbers_from_calls(self):
        text = "void f() {\n  Msg::D2GSSendInt('?', 1);\n  Msg::D2GSSendIntInt(\n 0x31, g(1, 2), 3);\n  Msg::D2GSSendCmd(99);\n}\n"
        self.assertEqual(messages.calls(text, "a.cpp"), [(0x3F, "a.cpp:2"), (0x31, "a.cpp:3"), (99, "a.cpp:5")])

    def test_a_number_it_cant_read_is_an_error(self):
        with self.assertRaises(messages.SourceError):
            messages.calls("Msg::D2GSSendCmd(nWhatever);", "a.cpp")

    def test_the_games_own_source(self):
        places = messages.places()
        self.assertEqual(set(range(1, 0x14)) - set(places), {0x0B, 0x12})
        self.assertTrue({0x14, 0x15, 0x66, 0x67, 0x68, 0x69, 0x6B, 0x6C, 0x6D} <= set(places))
        self.assertNotIn(0x6A, places)  # written, never called
        self.assertTrue(all(n < len(messages.wire.OUTGOING) and messages.wire.OUTGOING[n] for n in places))


if __name__ == "__main__":
    unittest.main()
