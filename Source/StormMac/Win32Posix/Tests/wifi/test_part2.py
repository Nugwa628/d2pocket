#!/usr/bin/env python3
"""Unit and fault-injection tests for P12 part 2 (A1-A5, B, C1-C4, D, E, F, Smaller)."""

import json
import os
import pathlib
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

HERE = pathlib.Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import bench
import disk
import fuzz
import items
import kill_moments
import net
import run
import suite
import test_unit


def _in_netns_cmd(py_code: str, *, mount: bool = False) -> subprocess.CompletedProcess:
    flags = "-rmn" if mount else "-rn"
    return subprocess.run(
        ["unshare", flags, "/bin/sh", "-c", 'ip link set lo up && exec "$@"', "_", sys.executable, "-c", py_code],
        capture_output=True,
        text=True,
        timeout=30,
    )


class TestNetnsAndNetVerify(unittest.TestCase):
    def test_loopback_only_netns_handles_down_tunnel_and_rejects_external(self):
        only_lo_and_tunl = (
            "1: lo: <LOOPBACK,UP,LOWER_UP> mtu 65536 qdisc noqueue state UNKNOWN mode DEFAULT group default qlen 1000\n"
            "2: tunl0@NONE: <NOARP> mtu 1480 qdisc noop state DOWN mode DEFAULT group default qlen 1000\n"
        )
        lo_addrs = "1: lo    inet 127.0.0.1/8 scope host lo\n1: lo    inet6 ::1/128 scope host\n"
        with mock.patch.object(
            subprocess,
            "run",
            side_effect=[
                subprocess.CompletedProcess(["ip"], 0, only_lo_and_tunl, ""),
                subprocess.CompletedProcess(["ip"], 0, lo_addrs, ""),
                subprocess.CompletedProcess(["ip"], 0, "", ""),
                subprocess.CompletedProcess(["ip"], 0, "", ""),
            ],
        ):
            self.assertTrue(bench.is_loopback_only_netns())

        with_eth = only_lo_and_tunl + "3: eth0: <BROADCAST,MULTICAST,UP,LOWER_UP> mtu 1500 state UP\n"
        with mock.patch.object(subprocess, "run", return_value=subprocess.CompletedProcess(["ip"], 0, with_eth, "")):
            self.assertFalse(bench.is_loopback_only_netns())

    def test_isolation_proof_inside_and_fault_outside_netns(self):
        proc = _in_netns_cmd(
            f"import json, sys; sys.path.insert(0, {str(HERE)!r}); import net; print(json.dumps(net.verify_isolation()))"
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        data = json.loads(proc.stdout)
        self.assertTrue(data["ok"])
        for p in data["probes"]:
            self.assertFalse(p["reachable"])
        with mock.patch.object(net, "is_loopback_only", return_value=False):
            with self.assertRaises(net.NetError):
                net.verify_isolation()

    def test_net_verify_fails_on_broken_shaping(self):
        with mock.patch.object(net, "reset"), mock.patch.object(net, "apply"), mock.patch.object(net, "slow_guest"):
            flat = {"ok": 6, "failed": 0, "median_ms": 0.1}
            zero_loss = {"sent": 100, "received": 100, "lost": 0, "loss_pct": 0.0, "median_ms": 0.1}
            with mock.patch.object(net, "measure_tcp", return_value=flat), mock.patch.object(net, "measure_udp", return_value=zero_loss):
                with self.assertRaises(net.NetError):
                    net.verify_self()

    def test_a4_noop_slow_guest_rejected_and_cut_restores_prior_shaping(self):
        with tempfile.TemporaryDirectory() as tmp:
            saves = pathlib.Path(tmp) / "saves"
            (saves / "d2").mkdir(parents=True)
            (saves / "d2" / "Hero.d2s").write_bytes(b"x")
            fake_bin = pathlib.Path(tmp) / "diablo2"
            fake_bin.write_text("#!/bin/sh\nexit 0\n", encoding="ascii")
            fake_bin.chmod(0o755)
            d2dir = pathlib.Path(tmp) / "d2data"
            d2dir.mkdir()
            p = subprocess.run(
                [
                    sys.executable, str(HERE / "run.py"),
                    "--bin", str(fake_bin), "--data-d2", str(d2dir), "--saves", str(saves),
                    "--out", str(pathlib.Path(tmp) / "out"),
                    "-n", "2", "--slow-guest", "Joinb",
                ],
                capture_output=True,
                text=True,
                timeout=15,
            )
            self.assertNotEqual(p.returncode, 0, "slow-guest without delay/loss/cut must fail at startup")

        # Inside netns: apply 40ms delay, run 0.3s cut, prove 40ms delay is restored & measured (~80ms RTT).
        code = f"""
import json, sys
sys.path.insert(0, {str(HERE)!r})
import net
net.reset()
net.apply(delay_ms=40)
net.cut(0.3)
after = net.measure_tcp("127.0.0.1", count=5)
qdiscs = [q.delay_ms for q in net.show() if q.kind == "netem"]
net.reset()
print(json.dumps({{"median_ms": after["median_ms"], "qdiscs": qdiscs}}))
"""
        proc = _in_netns_cmd(code)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        res = json.loads(proc.stdout)
        self.assertEqual(res["qdiscs"], [40.0])
        self.assertGreaterEqual(res["median_ms"], 55.0)


class TestFullDisk(unittest.TestCase):
    def test_small_tmpfs_enospc_and_cleanup(self):
        self.assertEqual(disk.parse_size("64K"), 64 * 1024)
        code = f"""
import json, pathlib, sys, tempfile
sys.path.insert(0, {str(HERE)!r})
import disk
with tempfile.TemporaryDirectory() as tmp:
    mnt = pathlib.Path(tmp) / "small"
    with disk.mount_small_fs(mnt, 64 * 1024) as d:
        try:
            d.verify_full()
            raise AssertionError("verify_full should have failed before fill")
        except disk.DiskError:
            pass
        d.fill(leave_bytes=0)
        full_res = d.verify_full()
        d.free_space()
    assert not disk.is_mounted(mnt)
    print(json.dumps(full_res))
"""
        proc = _in_netns_cmd(code, mount=True)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertTrue(json.loads(proc.stdout)["enospc"])


class TestReviewPointsAandB(unittest.TestCase):
    def _fixture(self, tmp: pathlib.Path):
        tables = test_unit._make_synthetic_tables()
        swd = test_unit._encode_extended_item("swd ", 0x11111111, items.ANIM_EQUIPMENT, body_loc=4, is_weapon=True)
        pot_belt = test_unit._encode_compact_item("hp1 ", items.ANIM_BELT)
        pot_inv = test_unit._encode_compact_item("hp1 ", items.ANIM_CONTAINER, page=items.INVPAGE_INVENTORY)
        start_a = test_unit._build_d2s("Hosta", [swd, pot_belt])
        after_a = test_unit._build_d2s("Hosta", [swd, pot_inv])
        start_b = test_unit._build_d2s("Joinb", [pot_belt])
        after_b = test_unit._build_d2s("Joinb", [pot_inv])
        sa, sb = tmp / "Hosta.d2s", tmp / "Joinb.d2s"
        sa.write_bytes(after_a)
        sb.write_bytes(after_b)
        players = [
            {
                "name": "Hosta", "role": "host", "save_path": sa, "start_save": start_a,
                "joined": True, "ingame": True, "left_properly": True, "exit_code": 0,
                "save_modified": True, "seen_players": 2,
                "expected_change": {"kind": "location_move", "from": "belt", "to": "inventory", "code": "hp1"},
            },
            {
                "name": "Joinb", "role": "guest", "save_path": sb, "start_save": start_b,
                "joined": True, "ingame": True, "left_properly": True, "exit_code": 0,
                "save_modified": True, "seen_players": 2,
                "expected_change": {"kind": "location_move", "from": "belt", "to": "inventory", "code": "hp1"},
            },
        ]
        return tables, players, start_b, after_b, sb

    def test_a5_old_save_written_back_caught_by_expected_world_change(self):
        with tempfile.TemporaryDirectory() as tmp:
            tables, players, start_b, _after_b, sb = self._fixture(pathlib.Path(tmp))
            res_ok = run.evaluate_run(players, tables)
            self.assertTrue(res_ok["ok"], res_ok)
            # Write the old save back: items count is identical, but the known world change is missing!
            sb.write_bytes(start_b)
            res_old = run.evaluate_run(players, tables)
            self.assertFalse(res_old["ok"])
            self.assertTrue(any(f["kind"] == "old_save_written_back" for f in res_old["faults"]), res_old)

    def test_a1_kill_verification_and_restart_unsets_env(self):
        with tempfile.TemporaryDirectory() as tmp:
            tables, players, _start_b, _after_b, _sb = self._fixture(pathlib.Path(tmp))
            # Expected kill on Joinb, but Joinb exited 0 (not killed) -> fault / not_proven.
            p_not_killed = [dict(players[0]), dict(players[1], kill_requested="write:1:before", kill_struck=False, exit_code=0)]
            r1 = run.evaluate_run(p_not_killed, tables)
            self.assertFalse(r1["ok"], r1)
            # Expected kill on Joinb struck by SIGKILL -> allowed for Joinb only; Hosta dying -9 is still a fault!
            p_killed_ok = [dict(players[0]), dict(players[1], kill_requested="write:1:before", kill_struck=True, exit_code=-9, left_properly=False, save_modified=False, expected_change=None)]
            p_killed_ok[1]["save_path"].write_bytes(p_killed_ok[1]["start_save"])
            r2 = run.evaluate_run(p_killed_ok, tables)
            self.assertTrue(r2["ok"], r2)
            p_wrong_victim = [dict(p_killed_ok[0], exit_code=-9), p_killed_ok[1]]
            r3 = run.evaluate_run(p_wrong_victim, tables)
            self.assertFalse(r3["ok"], r3)

            # restart_and_join must strip D2_WIFI_KILL from client.meta["env"].
            cfg = bench.BenchConfig(pathlib.Path("/bin/false"), None, None, pathlib.Path(tmp) / "s", pathlib.Path(tmp) / "o")
            with mock.patch.object(bench, "is_loopback_only_netns", return_value=True):
                b = bench.Bench(cfg, min_mem_gib=0)
                self.addCleanup(b.stop_all)
                rd = pathlib.Path(tmp) / "o" / "Joinb"
                rd.mkdir(parents=True)
                c = bench.Client("Joinb", "guest", "d2", "127.0.0.2", rd, rd / "Joinb.d2s", rd / "script.txt", rd / "log", meta={"env": {kill_moments.ENV_VAR: "write:1:before", "KEEP": "1"}})
                with mock.patch.object(b, "_spawn_process"), mock.patch.object(b, "_drive_to_game"), mock.patch.object(b, "wait_connected"):
                    b.restart_and_join(c)
                self.assertNotIn(kill_moments.ENV_VAR, c.meta["env"])
                self.assertEqual(c.meta["env"].get("KEEP"), "1")

    def test_a2_full_disk_still_full_proper_leave_and_save_attempt_proof(self):
        with tempfile.TemporaryDirectory() as tmp:
            tables, players, start_b, _after_b, sb = self._fixture(pathlib.Path(tmp))
            sb.write_bytes(start_b)
            # Case 1: full disk declared, still full after leave, left properly, NO sign of save attempt -> not_proven (NOT ok!).
            p_np = [dict(players[0]), dict(players[1], full_disk=True, full_disk_expected=True, full_disk_still_full=True, save_attempt_seen=False, save_modified=False, expected_change=None)]
            r_np = run.evaluate_run(p_np, tables)
            self.assertFalse(r_np["ok"])
            self.assertEqual(r_np["status"], "not_proven", r_np)
            # Case 2: space freed before leave -> failed!
            p_freed = [dict(players[0]), dict(players[1], full_disk=True, full_disk_expected=True, full_disk_still_full=False, save_attempt_seen=False, save_modified=False, expected_change=None)]
            r_freed = run.evaluate_run(p_freed, tables)
            self.assertFalse(r_freed["ok"])
            self.assertEqual(r_freed["status"], "failed", r_freed)
            # Case 3: player quit early without leaving properly -> failed (allow_unmodified must not excuse it)!
            p_quit = [dict(players[0]), dict(players[1], full_disk=True, full_disk_expected=True, full_disk_still_full=True, left_properly=False, save_attempt_seen=True, save_modified=False, expected_change=None)]
            r_quit = run.evaluate_run(p_quit, tables)
            self.assertFalse(r_quit["ok"])
            self.assertEqual(r_quit["status"], "failed", r_quit)
            # Case 4: full disk, still full, left properly, AND save failure logged -> passed!
            p_ok = [dict(players[0]), dict(players[1], full_disk=True, full_disk_expected=True, full_disk_still_full=True, left_properly=True, save_attempt_seen=True, save_modified=False, expected_change=None)]
            r_ok = run.evaluate_run(p_ok, tables)
            self.assertTrue(r_ok["ok"], r_ok)
            self.assertEqual(r_ok["status"], "passed")

    def test_a3_memory_reader_failure_is_fault_not_skipped(self):
        with tempfile.TemporaryDirectory() as tmp:
            cfg = bench.BenchConfig(pathlib.Path("/bin/false"), None, None, pathlib.Path(tmp) / "s", pathlib.Path(tmp) / "o")
            with mock.patch.object(bench, "is_loopback_only_netns", return_value=True):
                b = bench.Bench(cfg, min_mem_gib=0)
                self.addCleanup(b.stop_all)
                fake_c = mock.Mock(name="Hosta", alive=lambda: True, pid=os.getpid())
                import hands
                with mock.patch.object(hands, "Hands", side_effect=RuntimeError("no symbols")):
                    with self.assertRaises(bench.BenchError):
                        b.count_visible_players(fake_c)
            tables, players, _sb0, _sb1, _p = self._fixture(pathlib.Path(tmp))
            p_blind = [dict(players[0], seen_players=None, visibility_error="no symbols"), players[1]]
            r = run.evaluate_run(p_blind, tables)
            self.assertFalse(r["ok"])
            self.assertTrue(any(f["kind"] == "visibility_check_failed" for f in r["faults"]), r)

    def test_b_always_writes_result_json_on_crash_and_never_hardcodes_joined(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            saves = root / "saves"
            (saves / "d2").mkdir(parents=True)
            tables = test_unit._make_synthetic_tables()
            swd = test_unit._encode_extended_item("swd ", 0x11111111, items.ANIM_EQUIPMENT, body_loc=4, is_weapon=True)
            (saves / "d2" / "Hero.d2s").write_bytes(test_unit._build_d2s("Hero", [swd]))
            d2dir = root / "d2data"
            d2dir.mkdir()
            crash_bin = root / "crash_bin"
            crash_bin.write_text("#!/bin/sh\nkill -SEGV $$\n", encoding="ascii")
            crash_bin.chmod(0o755)
            out = root / "out"
            cfg = bench.BenchConfig(crash_bin, d2dir, None, saves, out)
            specs = [{"name": "Hosta", "role": "host", "game": "d2", "save": saves / "d2" / "Hero.d2s", "addr": "127.0.0.1", "env": {}}]
            with mock.patch.object(bench, "is_loopback_only_netns", return_value=True), \
                 mock.patch.object(net, "verify_isolation", return_value={"ok": True, "loopback_only": True, "probes": []}), \
                 mock.patch.object(items.GameTables, "from_data_dir", return_value=tables):
                res = run.execute_run(cfg, specs, game="d2")
            self.assertFalse(res["ok"])
            self.assertTrue((out / "result.json").is_file())
            self.assertFalse(res["players"][0]["joined"])
            self.assertTrue(any(f["player"] == "Hosta" and f["kind"] == "crashed_process" for f in res["faults"]), res)


class TestReviewPointC(unittest.TestCase):
    def test_c1_player_name_validation_and_marker_guarded_deletion(self):
        for bad in ("../foreign", "/tmp/foreign", "a/b", "X", "1bad", "TooLongPlayerName123", "has space"):
            with self.assertRaises(ValueError):
                bench.validate_player_name(bad)
        for good in ("Hosta", "Join_1", "P-2"):
            self.assertEqual(bench.validate_player_name(good), good)

        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            foreign = root / "foreign"
            foreign.mkdir()
            (foreign / "keep.txt").write_text("mine", encoding="ascii")
            saves = root / "saves"
            (saves / "d2").mkdir(parents=True)
            (saves / "d2" / "Hero.d2s").write_bytes(b"x")
            d2dir = root / "d2data"
            d2dir.mkdir()
            out = root / "out"
            # Path traversal and absolute path must fail before touching foreign!
            for spec in ("host:../foreign", f"host:{foreign}"):
                p = subprocess.run(
                    [sys.executable, str(HERE / "run.py"), "--bin", "/bin/false", "--data-d2", str(d2dir), "--saves", str(saves), "--out", str(out), "--player", spec],
                    capture_output=True, text=True, timeout=10,
                )
                self.assertNotEqual(p.returncode, 0)
                self.assertTrue((foreign / "keep.txt").is_file(), f"{spec} deleted foreign!")

            # Existing unmarked folder inside out with same name as a player must NOT be deleted!
            unmarked = out / "Hosta"
            unmarked.mkdir(parents=True)
            (unmarked / "keep.txt").write_text("mine", encoding="ascii")
            cfg = bench.BenchConfig(pathlib.Path("/bin/false"), d2dir, None, saves, out)
            with mock.patch.object(bench, "is_loopback_only_netns", return_value=True):
                b = bench.Bench(cfg, min_mem_gib=0)
                self.addCleanup(b.stop_all)
                with self.assertRaises(bench.BenchError):
                    b._prepare_client("Hosta", role="host", game="d2", save=saves / "d2" / "Hero.d2s", addr="127.0.0.1", seed=1)
            self.assertTrue((unmarked / "keep.txt").is_file())

    def test_c2_no_cleanup_registry(self):
        self.assertFalse(hasattr(run, "CleanupRegistry"))

    def test_c3_pidns_kill_child_on_sigkill_and_sighup(self):
        for sig in (signal.SIGKILL, signal.SIGHUP):
            with tempfile.TemporaryDirectory() as tmp:
                pidfile = pathlib.Path(tmp) / "child.pid"
                script = (
                    f"import os, pathlib, subprocess, sys, time; sys.path.insert(0, {str(HERE)!r}); import bench; "
                    f"bench.ensure_loopback_netns(['-c', open('/proc/self/cmdline').read().split('\\0')[2]]); "
                    f"p = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)']); "
                    f"pathlib.Path({str(pidfile)!r}).write_text(str(os.getpid()) + ' ' + str(p.pid)); time.sleep(60)"
                )
                helper = pathlib.Path(tmp) / "ns_child.py"
                helper.write_text(
                    f"import os, pathlib, signal, subprocess, sys, time\n"
                    f"sys.path.insert(0, {str(HERE)!r})\n"
                    f"import bench\n"
                    f"bench.ensure_loopback_netns([__file__])\n"
                    f"signal.signal(signal.SIGHUP, lambda *_: sys.exit(129))\n"
                    f"p = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'])\n"
                    f"pathlib.Path({str(pidfile)!r}).write_text('ready')\n"
                    f"time.sleep(60)\n",
                    encoding="ascii",
                )
                outer = subprocess.Popen([sys.executable, str(helper)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                try:
                    t0 = time.monotonic()
                    while not pidfile.exists() and time.monotonic() - t0 < 10:
                        time.sleep(0.05)
                    self.assertTrue(pidfile.exists(), "ns_child never reached ready state")
                    desc = subprocess.run(["pgrep", "-P", str(outer.pid)], capture_output=True, text=True).stdout.split()
                    os.kill(outer.pid, sig)
                    outer.wait(timeout=5)
                    time.sleep(0.25)
                    still = [pid for pid in desc if os.path.exists(f"/proc/{pid}")]
                    self.assertEqual(still, [], f"descendants survived {sig}: {still}")
                finally:
                    if outer.poll() is None:
                        outer.kill()
                        outer.wait(timeout=3)

    def test_c4_per_out_lock_refuses_second_run(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = pathlib.Path(tmp) / "out"
            lock1 = bench.acquire_out_lock(out)
            try:
                with self.assertRaises(bench.BenchError):
                    bench.acquire_out_lock(out)
            finally:
                bench.release_out_lock(lock1)
            lock2 = bench.acquire_out_lock(out)
            bench.release_out_lock(lock2)


class TestReviewPointDandE(unittest.TestCase):
    def test_d_fuzz_multiline_args_and_no_hardcoded_pc_path(self):
        self.assertFalse(hasattr(fuzz, "DEFAULT_MBEDTLS_DIR"))
        self.assertNotIn("/storage/", (HERE / "fuzz.py").read_text(encoding="utf-8"))
        repo = HERE.parents[4]
        targets = {t.name: t for t in fuzz.discover_targets(repo)}
        self.assertIn("d2_save_check_fuzz", targets)
        if "d2_net_receive_fuzz" in targets:
            self.assertIn("-runs=30000", targets["d2_net_receive_fuzz"].default_args)

    def test_d_fuzz_40m_provenance_early_exit_invalidation_and_skip_77(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            repo = root / "repo"
            mbed = root / "mbedtls"
            (mbed / "library").mkdir(parents=True)
            (mbed / "library/ssl_tls.c").write_text("int f(){return 0;}\n", encoding="ascii")
            (repo / "Source/StormMac/Win32Posix/Tests").mkdir(parents=True)
            (repo / "cmake/mbedtls/config").mkdir(parents=True)
            (repo / "cmake/wifi").mkdir(parents=True)
            tls_cpp = repo / "Source/StormMac/Win32Posix/WifiTls.cpp"
            tls_h = repo / "Source/StormMac/Win32Posix/WifiTls.h"
            gate_fuzz = repo / "Source/StormMac/Win32Posix/Tests/WifiGateFuzz.cpp"
            tls_cpp.write_text("// tls v1\n", encoding="ascii")
            tls_h.write_text("// hdr v1\n", encoding="ascii")
            gate_fuzz.write_text("// fuzz v1\n", encoding="ascii")
            (repo / "cmake/mbedtls/config/mbedtls_config.h").write_text("#define A 1\n", encoding="ascii")
            (repo / "cmake/wifi/p5.cmake").write_text(
                "add_executable(d2_wifi_gate_fuzz WifiGateFuzz.cpp WifiTls.cpp)\n"
                "add_executable(d2_wifi_other_fuzz WifiOtherFuzz.cpp)\n",
                encoding="ascii",
            )
            lane = root / "lane"
            shutil.copytree(repo, lane / "src")
            bdir = lane / "src/build/asan"
            bdir.mkdir(parents=True)

            def mkexe(name, body):
                p = bdir / name
                p.write_text("#!/bin/sh\n" + body, encoding="ascii")
                p.chmod(0o755)
                return p

            # 1. Partial skip must NOT be "passed" and must exit 77.
            mkexe("d2_wifi_gate_fuzz", "sleep 1.1; echo 'stat::number_of_executed_units: 500'; exit 0\n")
            with mock.patch.object(fuzz, "MIN_HANDSHAKE_SECONDS", 1):
                rc = fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(root / "w_skip"), "--mode", "timed", "--seconds", "1"])
            self.assertEqual(rc, bench.SKIP_EXIT_CODE)
            r_skip = json.loads((root / "w_skip/fuzz_result.json").read_text(encoding="utf-8"))
            self.assertNotEqual(r_skip["status"], "passed")

            # 2. Early exit in timed mode must fail (not pass).
            mkexe("d2_wifi_gate_fuzz", "echo 'stat::number_of_executed_units: 5'; exit 0\n")
            rc = fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(root / "w_early"), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "5"])
            self.assertEqual(rc, 1)

            # 3. 0 runs in timed mode must NOT pass and must say run again.
            mkexe("d2_wifi_gate_fuzz", "sleep 1.1; exit 0\n")
            fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--work", str(root / "w_zero"), "--record-build", str(lane)])
            with mock.patch.object(fuzz, "MIN_HANDSHAKE_SECONDS", 1):
                rc = fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(root / "w_zero"), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
            self.assertEqual(rc, 1)
            self.assertEqual(fuzz.check_handshake_status(repo, mbed, root / "w_zero/state")["verdict"], "run again")

            # 4. Unrecorded binary (no --record-build) cannot prove provenance -> run again.
            mkexe("d2_wifi_gate_fuzz", "sleep 1.1; echo 'stat::number_of_executed_units: 5000'; exit 0\n")
            with mock.patch.object(fuzz, "MIN_HANDSHAKE_SECONDS", 1):
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(root / "w_old"), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
            self.assertEqual(fuzz.check_handshake_status(repo, mbed, root / "w_old/state")["verdict"], "run again")

            # 5. Corpus mode never qualifies as a 40m handshake approval.
            mkexe("d2_wifi_gate_fuzz", "sleep 1.1; echo 'stat::number_of_executed_units: 5000'; exit 0\n")
            fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--work", str(root / "w_corp"), "--record-build", str(lane)])
            with mock.patch.object(fuzz, "MIN_HANDSHAKE_SECONDS", 1):
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(root / "w_corp"), "--target", "d2_wifi_gate_fuzz", "--mode", "corpus"])
            self.assertEqual(fuzz.check_handshake_status(repo, mbed, root / "w_corp/state")["verdict"], "run again")

            # 6. Source edited during run must not approve.
            mkexe("d2_wifi_gate_fuzz", f"sleep 0.2; echo '// edit' >> {tls_cpp}; sleep 1.0; echo 'stat::number_of_executed_units: 5000'; exit 0\n")
            fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--work", str(root / "w_edit"), "--record-build", str(lane)])
            with mock.patch.object(fuzz, "MIN_HANDSHAKE_SECONDS", 1):
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(root / "w_edit"), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
            self.assertEqual(fuzz.check_handshake_status(repo, mbed, root / "w_edit/state")["verdict"], "run again")
            # Sync lane/src back to repo after the edit test.
            (lane / "src/Source/StormMac/Win32Posix/WifiTls.cpp").write_text(tls_cpp.read_text(encoding="ascii"), encoding="ascii")

            # 7. Clean timed run approves -> then WifiTls.h / WifiGateFuzz.cpp change -> run again; later crash on same sources cancels approval!
            w_ok = root / "w_ok"
            mkexe("d2_wifi_gate_fuzz", "sleep 1.1; echo 'stat::number_of_executed_units: 5000'; exit 0\n")
            self.assertEqual(fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--work", str(w_ok), "--record-build", str(lane)]), 0)
            with mock.patch.object(fuzz, "MIN_HANDSHAKE_SECONDS", 1):
                rc = fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(w_ok), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
                self.assertEqual(rc, 0)
                self.assertEqual(fuzz.check_handshake_status(repo, mbed, w_ok / "state")["verdict"], "up to date")

                orig_h = tls_h.read_text(encoding="ascii")
                tls_h.write_text(orig_h + "// h2\n", encoding="ascii")
                self.assertEqual(fuzz.check_handshake_status(repo, mbed, w_ok / "state")["verdict"], "run again")
                tls_h.write_text(orig_h, encoding="ascii")

                orig_gf = gate_fuzz.read_text(encoding="ascii")
                gate_fuzz.write_text(orig_gf + "// g2\n", encoding="ascii")
                self.assertEqual(fuzz.check_handshake_status(repo, mbed, w_ok / "state")["verdict"], "run again")
                gate_fuzz.write_text(orig_gf, encoding="ascii")
                self.assertEqual(fuzz.check_handshake_status(repo, mbed, w_ok / "state")["verdict"], "up to date")

                # Later failed run on SAME sources cancels approval!
                mkexe("d2_wifi_gate_fuzz", "echo x > $(echo \"$@\" | sed 's/.*-artifact_prefix=\\([^ ]*\\).*/\\1/')crash-1; exit 77\n")
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--work", str(w_ok), "--record-build", str(lane)])
                rc_fail = fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(w_ok), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
                self.assertEqual(rc_fail, 1)
                self.assertEqual(fuzz.check_handshake_status(repo, mbed, w_ok / "state")["verdict"], "run again")

    def test_e_builtin_4gb_and_time_limits(self):
        for fname in ("bench.py", "run.py", "fuzz.py", "kill_moments.py"):
            self.assertNotIn("/bin/limit", (HERE / fname).read_text(encoding="utf-8"))
        # Verify built-in helper sets hard_rss_limit_mb=4000 and handles timeout cleanly without traceback.
        env = bench.limited_env({})
        self.assertIn("hard_rss_limit_mb=4000", env["ASAN_OPTIONS"])
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            sleeper = root / "hang.py"
            sleeper.write_text("#!/usr/bin/env python3\nimport time; time.sleep(30)\n", encoding="ascii")
            sleeper.chmod(0o755)
            rc = kill_moments._main(["--work", str(root / "kw"), "--timeout", "1", "--", sys.executable, str(sleeper)])
            self.assertNotEqual(rc, 0)
            self.assertTrue((root / "kw/kill_sweep.json").is_file())


class TestReviewPointF(unittest.TestCase):
    def test_f_kill_moments_rules_exact_match_and_check_required(self):
        # half is ONLY allowed for write!
        self.assertEqual(kill_moments.format_spec("write", 1, "half"), "write:1:half")
        for non_write in ("sync", "rename", "message"):
            with self.assertRaises(ValueError):
                kill_moments.format_spec(non_write, 1, "half")
            with self.assertRaises(ValueError):
                kill_moments.parse_spec(f"{non_write}:1:half")

        # Invalid value ends kill_probe immediately with clear error.
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            st = root / "state"
            st.mkdir()
            bad_p = subprocess.run(
                [sys.executable, str(HERE / "kill_probe.py"), "atomic", str(st)],
                env=dict(os.environ, **{kill_moments.ENV_VAR: "sync:1:half"}),
                capture_output=True, text=True, timeout=10,
            )
            self.assertNotEqual(bad_p.returncode, 0)
            self.assertIn("half", bad_p.stderr.lower())

            # CLI without --check must report not_proven (exit 3), never ok!
            rc_nocheck = kill_moments._main(["--work", str(root / "kw_nc"), "--", sys.executable, str(HERE / "kill_probe.py"), "atomic", str(st)])
            self.assertEqual(rc_nocheck, 3)
            data_nc = json.loads((root / "kw_nc/kill_sweep.json").read_text(encoding="utf-8"))
            self.assertEqual(data_nc["status"], "not_proven")
            self.assertFalse(data_nc["ok"])

            # Sweeper catches wrong_moment (SIGKILL struck a different moment name/index than counted)!
            sweeper = kill_moments.MomentSweeper(root / "kw_wm")
            def run_mode(mode):
                def _r(extra_env):
                    (st / "save.dat").write_text("OLD_VALID_V1\n", encoding="ascii")
                    return kill_moments.run_limited([sys.executable, str(HERE / "kill_probe.py"), mode, str(st)], env=dict(os.environ, **extra_env), timeout=10)
                return _r

            moments = sweeper.count(run_mode("atomic"))
            # Per-process log filename includes PID.
            logs = list((root / "kw_wm/count_logs").glob("kill-*.log"))
            self.assertEqual(len(logs), 1)
            res_ok = sweeper.sweep(run_mode("atomic"), lambda _m, _p: None, moments=moments)
            self.assertTrue(res_ok["ok"], res_ok)

            res_wm = sweeper.sweep(run_mode("wrong_moment"), lambda _m, _p: None, moments=moments[:1])
            self.assertFalse(res_wm["ok"])
            self.assertTrue(any(f["kind"] == "wrong_moment" for f in res_wm["faults"]), res_wm)

            # Built without kill points -> not_proven!
            res_nkp = sweeper.sweep(run_mode("no_kill_points"), lambda _m, _p: None, moments=moments[:1])
            self.assertFalse(res_nkp["ok"])
            self.assertEqual(res_nkp["status"], "not_proven", res_nkp)


class TestSmaller(unittest.TestCase):
    def test_suite_all_bogus_is_error_and_skipped_never_passed(self):
        for name in ("t0", "t2", "t3", "t5", "t6", "hostile"):
            res = suite.run_test(name)
            self.assertEqual(res["status"], "skipped")
            self.assertTrue(res["reason"].startswith("skipped, needs "))
        self.assertEqual(suite._main(["all", "bogus"]), 2)


class TestRound2Review(unittest.TestCase):
    def test_r2_1_kill_clears_stale_logs_and_verifies_name(self):
        # Stale log in _kill_logs must be removed, and name mismatch in kill log must fail.
        with tempfile.TemporaryDirectory() as tmp:
            tables = test_unit._make_synthetic_tables()
            pot = test_unit._encode_compact_item("hp1 ", items.ANIM_BELT)
            sa, sb = pathlib.Path(tmp) / "Hosta.d2s", pathlib.Path(tmp) / "Joinb.d2s"
            raw_a, raw_b = test_unit._build_d2s("Hosta", [pot]), test_unit._build_d2s("Joinb", [pot])
            sa.write_bytes(raw_a)
            sb.write_bytes(raw_b)
            # Kill log has wrong name compared to requested name even if kill_struck was set.
            p_wrong = [
                {"name": "Hosta", "role": "host", "save_path": sa, "start_save": raw_a, "joined": True, "ingame": True, "left_properly": True, "exit_code": 0, "save_modified": True, "seen_players": 2},
                {"name": "Joinb", "role": "guest", "save_path": sb, "start_save": raw_b, "joined": True, "ingame": True, "left_properly": False, "exit_code": -9, "save_modified": False, "seen_players": 2,
                 "kill_requested": "write:1:before", "kill_expected_name": "save.d2s", "kill_struck_entry": ("write", 1, "other.d2s"), "kill_struck": True},
            ]
            r = run.evaluate_run(p_wrong, tables)
            self.assertFalse(r["ok"])
            self.assertTrue(any(f["kind"] == "wrong_moment" for f in r["faults"]), r)
            # Empty name in kill log must also fail.
            p_empty = [dict(p_wrong[0]), dict(p_wrong[1], kill_expected_name=None, kill_struck_entry=("write", 1, ""))]
            r_empty = run.evaluate_run(p_empty, tables)
            self.assertFalse(r_empty["ok"])
            self.assertTrue(any(f["kind"] == "wrong_moment" for f in r_empty["faults"]), r_empty)

    def test_r2_2_kill_mode_single_line_for_n_gt_1_and_message_after(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            st = root / "state"
            st.mkdir()
            (st / "save.dat").write_text("OLD_VALID_V1\n", encoding="ascii")
            kdir = root / "klog"
            # Kill at sync:2:before -> must write EXACTLY ONE line "sync 2 dir" and NOT fail parsing!
            spec = kill_moments.format_spec("sync", 2, "before", log_dir=kdir)
            p = subprocess.run(
                [sys.executable, str(HERE / "kill_probe.py"), "atomic", str(st)],
                env=dict(os.environ, **{kill_moments.ENV_VAR: spec}),
                capture_output=True, text=True, timeout=10,
            )
            self.assertEqual(p.returncode, -signal.SIGKILL)
            logs = list(kdir.glob("kill-*.log"))
            self.assertEqual(len(logs), 1)
            lines = [ln for ln in logs[0].read_text(encoding="utf-8").splitlines() if ln.strip()]
            self.assertEqual(len(lines), 1, f"kill mode must write exactly 1 line, got: {lines}")
            m = kill_moments.parse_kill_log(logs[0])
            self.assertEqual((m.kind, m.kind_index, m.detail), ("sync", 2, "dir"))

            # Sweep with sync:2 must succeed using single-line kill log.
            sweeper = kill_moments.MomentSweeper(root / "sw")
            def runner(extra_env):
                (st / "save.dat").write_text("OLD_VALID_V1\n", encoding="ascii")
                return kill_moments.run_limited([sys.executable, str(HERE / "kill_probe.py"), "atomic", str(st)], env=dict(os.environ, **extra_env), timeout=10)
            moments = sweeper.count(runner)
            res = sweeper.sweep(runner, lambda _m, _p: None, moments=moments, kind="sync", when="before")
            self.assertTrue(res["ok"], res)

            # message:1:after must write sent.msg BEFORE killing (after send returned).
            (st / "sent.msg").unlink(missing_ok=True)
            kdir2 = root / "klog2"
            p2 = subprocess.run(
                [sys.executable, str(HERE / "kill_probe.py"), "atomic", str(st)],
                env=dict(os.environ, **{kill_moments.ENV_VAR: kill_moments.format_spec("message", 1, "after", log_dir=kdir2)}),
                capture_output=True, text=True, timeout=10,
            )
            self.assertEqual(p2.returncode, -signal.SIGKILL)
            self.assertTrue((st / "sent.msg").is_file(), "message:1:after must kill AFTER send returned")

    def test_r2_3_fuzz_only_record_build_lane_mandatory_mbedtls_and_permanent_finding_cancel(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            repo = root / "repo"
            mbed = root / "mbedtls"
            (mbed / "library").mkdir(parents=True)
            (mbed / "library/ssl_tls.c").write_text("int f(){return 0;}\n", encoding="ascii")
            (repo / "Source/StormMac/Win32Posix/Tests").mkdir(parents=True)
            (repo / "cmake/mbedtls/config").mkdir(parents=True)
            (repo / "cmake/wifi").mkdir(parents=True)
            (repo / "Source/StormMac/Win32Posix/WifiTls.cpp").write_text("// tls\n", encoding="ascii")
            (repo / "Source/StormMac/Win32Posix/WifiTls.h").write_text("// h\n", encoding="ascii")
            (repo / "Source/StormMac/Win32Posix/Tests/WifiGateFuzz.cpp").write_text("// gf\n", encoding="ascii")
            (repo / "cmake/mbedtls/config/mbedtls_config.h").write_text("#define X 1\n", encoding="ascii")
            (repo / "cmake/wifi/p5.cmake").write_text("add_executable(d2_wifi_gate_fuzz WifiGateFuzz.cpp WifiTls.cpp)\n", encoding="ascii")

            # 1. Missing --mbedtls-dir must be an error for --check-handshake and handshake runs.
            rc_nombed = fuzz._main(["--repo", str(repo), "--work", str(root / "w0"), "--check-handshake"])
            self.assertNotEqual(rc_nombed, 0)
            self.assertEqual(rc_nombed, 2)

            # 2. Copied/touched binary WITHOUT --record-build LANE must NOT count -> run again!
            bdir = root / "loose_bin"
            bdir.mkdir()
            exe = bdir / "d2_wifi_gate_fuzz"
            exe.write_text("#!/bin/sh\nsleep 1.1; echo 'stat::number_of_executed_units: 5000'; exit 0\n", encoding="ascii")
            exe.chmod(0o755)
            with mock.patch.object(fuzz, "MIN_HANDSHAKE_SECONDS", 1):
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(bdir), "--work", str(root / "w_unrec"), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
                self.assertEqual(fuzz.check_handshake_status(repo, mbed, root / "w_unrec/state")["verdict"], "run again")

            # 3. --record-build LANE_FOLDER verifies lane/src matches repo and binary is under lane/src/build/.
            lane = root / "lane"
            shutil.copytree(repo, lane / "src")
            lane_bin_dir = lane / "src/build/asan"
            lane_bin_dir.mkdir(parents=True)
            lane_exe = lane_bin_dir / "d2_wifi_gate_fuzz"
            lane_exe.write_text("#!/bin/sh\nsleep 1.1; echo 'stat::number_of_executed_units: 5000'; exit 0\n", encoding="ascii")
            lane_exe.chmod(0o755)
            w_lane = root / "w_lane"
            record = ["--repo", str(repo), "--work", str(w_lane), "--record-build", str(lane), "--mbedtls-dir"]
            # A program older than the lane's sources or the library: that build failed, or was one of another target.
            for newer in (lane / "src/Source/StormMac/Win32Posix/WifiTls.cpp", mbed / "library/ssl_tls.c"):
                old = newer.stat()
                os.utime(newer, ns=(old.st_atime_ns, lane_exe.stat().st_mtime_ns + 10**9))
                self.assertNotEqual(fuzz._main([*record, str(mbed)]), 0, newer.name)
                os.utime(newer, ns=(old.st_atime_ns, old.st_mtime_ns))
            rc_rec = fuzz._main([*record, str(mbed)])
            self.assertEqual(rc_rec, 0)
            with mock.patch.object(fuzz, "MIN_HANDSHAKE_SECONDS", 1):
                rc_run = fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(lane_bin_dir), "--work", str(w_lane), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
                self.assertEqual(rc_run, 0)
                self.assertEqual(fuzz.check_handshake_status(repo, mbed, w_lane / "state")["verdict"], "up to date")

                # 4. A finding on these sources cancels approval FOR GOOD, even if a clean run follows!
                lane_exe.write_text("#!/bin/sh\necho x > $(echo \"$@\" | sed 's/.*-artifact_prefix=\\([^ ]*\\).*/\\1/')crash-1; exit 77\n", encoding="ascii")
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--work", str(w_lane), "--record-build", str(lane)])
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(lane_bin_dir), "--work", str(w_lane), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
                # Even a subsequent clean run on the SAME sources must stay "run again"!
                lane_exe.write_text("#!/bin/sh\nsleep 1.1; echo 'stat::number_of_executed_units: 5000'; exit 0\n", encoding="ascii")
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--work", str(w_lane), "--record-build", str(lane)])
                fuzz._main(["--repo", str(repo), "--mbedtls-dir", str(mbed), "--build-dir", str(lane_bin_dir), "--work", str(w_lane), "--target", "d2_wifi_gate_fuzz", "--mode", "timed", "--seconds", "1"])
                self.assertEqual(fuzz.check_handshake_status(repo, mbed, w_lane / "state")["verdict"], "run again")

    def test_a_folder_without_the_library_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(ValueError, "is not the Mbed TLS library"):
                fuzz.compute_handshake_checksums(HERE.parents[4], pathlib.Path(tmp))

    def test_r2_4_aborted_run_marks_others_not_checked_not_crashed_none(self):
        with tempfile.TemporaryDirectory() as tmp:
            tables = test_unit._make_synthetic_tables()
            pot = test_unit._encode_compact_item("hp1 ", items.ANIM_BELT)
            sa, sb = pathlib.Path(tmp) / "Hosta.d2s", pathlib.Path(tmp) / "Joinb.d2s"
            raw_a, raw_b = test_unit._build_d2s("Hosta", [pot]), test_unit._build_d2s("Joinb", [pot])
            sa.write_bytes(raw_a)
            sb.write_bytes(raw_b)
            players = [
                {"name": "Hosta", "role": "host", "save_path": sa, "start_save": raw_a, "joined": True, "ingame": True, "left_properly": False, "exit_code": -11, "save_modified": False, "seen_players": 2, "died_at": 1.0},
                {"name": "Joinb", "role": "guest", "save_path": sb, "start_save": raw_b, "joined": True, "ingame": True, "left_properly": False, "exit_code": None, "save_modified": False, "seen_players": 2, "expected_change": {"kind": "dropped", "code": "hp1"}},
            ]
            r = run.evaluate_run(players, tables, run_aborted=True)
            self.assertFalse(r["ok"])
            # Joinb was still alive when run aborted: must be not_checked, NOT crashed_process/did_not_leave/old_save!
            jb_faults = [f for f in r["faults"] if f.get("player") == "Joinb"]
            self.assertEqual(jb_faults, [], f"unexpected faults for not-checked Joinb: {jb_faults}")
            self.assertEqual(r["saves"]["Joinb"]["status"], "not_checked")

            # When both die at different times, the one that died first is reported first!
            p_gf = [
                {"name": "Hosta", "role": "host", "save_path": sa, "start_save": raw_a, "joined": True, "ingame": True, "left_properly": False, "exit_code": -11, "save_modified": False, "seen_players": 2, "died_at": 2.0},
                {"name": "Joinb", "role": "guest", "save_path": sb, "start_save": raw_b, "joined": True, "ingame": True, "left_properly": False, "exit_code": -9, "save_modified": False, "seen_players": 2, "died_at": 1.0},
            ]
            r_gf = run.evaluate_run(p_gf, tables, run_aborted=True)
            crashed_order = [f["player"] for f in r_gf["faults"] if f["kind"] == "crashed_process"]
            self.assertEqual(crashed_order, ["Joinb", "Hosta"])

    def test_r2_5_10_13_belt_move_opens_inventory_first_wait_timeout_and_readme_note(self):
        # 5: _make_known_world_change must open inventory panel BEFORE reading _free_inv_cell.
        order: list[str] = []
        class FakeItem:
            def __init__(self, code, col=0, row=0, width=1, height=1):
                self.code, self.col, self.row, self.width, self.height = code, col, row, width, height
        class FakeHands:
            def __init__(self, _b, _c):
                self.inv_open = False
                self.on_cursor = []
            def panel(self, name, key, want=True):
                order.append(f"panel:{name}:{want}")
                self.inv_open = want
            def open_panels(self):
                return {"inventory"} if self.inv_open else set()
            def sym(self, _name):
                return 0
            def mem(self, _addr, _n):
                order.append(f"grid_read:open={self.inv_open}")
                return b"\x0a\x04" if self.inv_open else b"\x00\x00"
            def items(self, mode=None, page=None):
                if mode == 2:
                    return [FakeItem("hp1", col=0)]
                if mode == 4:
                    return list(self.on_cursor)
                if page == "inventory":
                    return []
                return [FakeItem("hp1", col=0)]
            def click(self, x, y, pause=0.0):
                order.append(f"click:{x},{y}")
                self.on_cursor = [FakeItem("hp1")]
            def wait(self, _desc, pred, _timeout):
                assert pred()
            def lay(self, page, c, r):
                order.append(f"lay:{page}:{c},{r}")
                self.on_cursor = []
        class FakeClient:
            name = "Hosta"
            def alive(self):
                return True
        import hands
        with mock.patch.object(hands, "Hands", FakeHands):
            ch = run._make_known_world_change(None, FakeClient())
        self.assertEqual(ch["kind"], "location_move")
        self.assertEqual(ch["from"], "belt")
        self.assertEqual(ch["to"], "inventory")
        self.assertEqual(order[0], "panel:inventory:True")
        self.assertEqual(order[1], "grid_read:open=True")

        # 10: script wait honors --timeout deadline instead of sleeping past it.
        t0 = time.monotonic()
        with self.assertRaises(TimeoutError):
            run._sleep_until(30.0, t0 + 0.3, "script:wait")
        self.assertLess(time.monotonic() - t0, 1.5)

        # 13: README documents that plain kill (SIGTERM) is ignored inside PID namespace.
        readme = (HERE / "README.md").read_text(encoding="utf-8")
        self.assertIn("SIGTERM", readme)
        self.assertIn("kill -9", readme)

    def test_r2_6_7_8_nospace_dir_disk_never_filled_and_no_world_change_not_proven(self):
        with tempfile.TemporaryDirectory() as tmp:
            tables = test_unit._make_synthetic_tables()
            pot = test_unit._encode_compact_item("hp1 ", items.ANIM_BELT)
            sa, sb = pathlib.Path(tmp) / "Hosta.d2s", pathlib.Path(tmp) / "Joinb.d2s"
            raw_a, raw_b = test_unit._build_d2s("Hosta", [pot]), test_unit._build_d2s("Joinb", [pot])
            sa.write_bytes(raw_a)
            sb.write_bytes(raw_b)
            # 6: bench.py must not match 'nospace' from folder path in log.
            self.assertNotIn("save_fail_rx", (HERE / "bench.py").read_text(encoding="utf-8"))
            # 7: full_disk mounted but never filled -> disk_never_filled in not_proven.
            p_nf = [
                {"name": "Hosta", "role": "host", "save_path": sa, "start_save": raw_a, "joined": True, "ingame": True, "left_properly": True, "exit_code": 0, "save_modified": True, "seen_players": 2},
                {"name": "Joinb", "role": "guest", "save_path": sb, "start_save": raw_b, "joined": True, "ingame": True, "left_properly": True, "exit_code": 0, "save_modified": True, "seen_players": 2, "full_disk": True, "full_disk_expected": False, "full_disk_ever_filled": False},
            ]
            r7 = run.evaluate_run(p_nf, tables)
            self.assertEqual(r7["status"], "not_proven")
            self.assertTrue(any(u["kind"] == "disk_never_filled" for u in r7["not_proven"]), r7)
            # 8: --no-world-change -> world_change_skipped in not_proven.
            p_nw = [dict(p_nf[0]), dict(p_nf[1], full_disk=False)]
            r8 = run.evaluate_run(p_nw, tables, not_proven=[{"kind": "world_change_skipped", "player": None, "detail": "skipped"}])
            self.assertEqual(r8["status"], "not_proven")
            self.assertTrue(any(u["kind"] == "world_change_skipped" for u in r8["not_proven"]), r8)

    def test_r2_9_11_lock_keeps_other_result_json_and_mount_guard(self):
        # 9: second run refused by lock must NOT overwrite existing result.json!
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            out = root / "out"
            out.mkdir()
            res_f = out / "result.json"
            res_f.write_text('{"sentinel": 123}', encoding="ascii")
            saves = root / "saves"
            (saves / "d2").mkdir(parents=True)
            (saves / "d2/Hero.d2s").write_bytes(b"x")
            d2dir = root / "d2data"
            d2dir.mkdir()
            lock = bench.acquire_out_lock(out)
            try:
                p = subprocess.run(
                    [sys.executable, str(HERE / "run.py"), "--bin", "/bin/false", "--data-d2", str(d2dir), "--saves", str(saves), "--out", str(out), "-n", "1"],
                    capture_output=True, text=True, timeout=15,
                )
                self.assertNotEqual(p.returncode, 0)
                self.assertEqual(res_f.read_text(encoding="ascii"), '{"sentinel": 123}')
            finally:
                bench.release_out_lock(lock)

        # 11: safe_remove_bench_dir must refuse if /proc/self/mountinfo shows a mount below target!
        code = f"""
import pathlib, sys, tempfile
sys.path.insert(0, {str(HERE)!r})
import bench, disk
with tempfile.TemporaryDirectory() as tmp:
    out = pathlib.Path(tmp) / "with a space"  # /proc writes it as \\040
    pl = out / "Hosta"
    pl.mkdir(parents=True)
    (pl / bench.BENCH_MARKER).write_text("pid=1\\n")
    mnt = pl / "sub"
    with disk.mount_small_fs(mnt, 64 * 1024):
        (mnt / "keep.txt").write_text("safe")
        try:
            bench.safe_remove_bench_dir(out, pl)
            raise SystemExit(2)
        except bench.BenchError:
            pass
        assert (mnt / "keep.txt").is_file()
"""
        proc = _in_netns_cmd(code, mount=True)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)

    def test_r2_12_timeout_kills_whole_process_group(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            pidf = root / "gc.pid"
            spawner = root / "spawner.sh"
            spawner.write_text(f"#!/bin/sh\nsleep 60 &\necho $! > {pidf}\nsleep 60\n", encoding="ascii")
            spawner.chmod(0o755)
            with self.assertRaises(subprocess.TimeoutExpired):
                bench.run_limited([str(spawner)], timeout=1.0)
            time.sleep(0.2)
            self.assertTrue(pidf.is_file())
            gc_pid = int(pidf.read_text(encoding="ascii").strip())
            self.assertFalse(os.path.exists(f"/proc/{gc_pid}"), f"grandchild {gc_pid} survived timeout!")

    def test_r2_14_unused_helpers_removed(self):
        self.assertFalse(hasattr(kill_moments, "kill_env"))
        self.assertFalse(hasattr(bench.Bench, "client_port"))
        self.assertFalse(hasattr(net, "measure_ping"))
        self.assertFalse(hasattr(run, "_serialize_item_diff"))
        self.assertFalse(hasattr(run, "_pick_saves"))

    def test_r2_16_relay_filter_end_hook_and_main_refused_identity(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            mod = root / "myflt.py"
            ended_log = root / "ended.txt"
            mod.write_text(
                "import pathlib, relay\n"
                "class RefusingEndFilter:\n"
                "    def feed(self, way, data):\n"
                "        if b'BAD' in data:\n"
                "            raise relay.Refused('blocked by filter')\n"
                "        return data\n"
                "    def end(self, way):\n"
                f"        with open({str(ended_log)!r}, 'a') as fp: fp.write(way + '\\n')\n",
                encoding="ascii",
            )
            # Run relay.py as a real __main__ subprocess inside unshare -rn with a live echo server on :4000.
            driver = f"""
import os, pathlib, signal, socket, subprocess, sys, threading, time
rec = pathlib.Path({str(root / 'wire.jsonl')!r})
srv = socket.create_server(('127.0.0.1', 4000))
def echo():
    for _ in range(2):
        c, _ = srv.accept()
        with c:
            while d := c.recv(1024):
                c.sendall(d)
th = threading.Thread(target=echo, daemon=True)
th.start()
env = dict(os.environ, PYTHONPATH={str(root)!r} + os.pathsep + {str(HERE)!r})
proc = subprocess.Popen(
    [sys.executable, {str(HERE / 'relay.py')!r}, str(rec), '--filter', 'myflt:RefusingEndFilter'],
    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
)
try:
    line = proc.stdout.readline().strip()
    assert line == 'ready', f'expected ready, got {{line!r}} stderr={{proc.stderr.read()!r}}'
    s1 = socket.create_connection(('127.0.0.1', 4001))
    s1.sendall(b'OK'); assert s1.recv(16) == b'OK'; s1.close()
    s2 = socket.create_connection(('127.0.0.1', 4001))
    s2.sendall(b'BAD'); s2.recv(16); s2.close()
    time.sleep(0.2)
    proc.send_signal(signal.SIGTERM)
    out, err = proc.communicate(timeout=5)
    assert proc.returncode == 0, f'rc={{proc.returncode}} err={{err}}'
finally:
    if proc.poll() is None:
        proc.kill(); proc.wait(timeout=3)
    srv.close()
text = rec.read_text()
assert 'blocked by filter' in text, text
"""
            p = _in_netns_cmd(driver)
            self.assertEqual(p.returncode, 0, p.stderr + p.stdout)
            self.assertTrue(ended_log.is_file(), "filter.end(way) was never called")
            ways = set(ended_log.read_text(encoding="ascii").splitlines())
            self.assertEqual(ways, {"C", "S"})

    def test_a_filter_that_breaks_closes_the_whole_connection(self):
        for broken in ("raise ValueError('oops')", "return None"):
            with self.subTest(broken), tempfile.TemporaryDirectory() as tmp:
                code = f"""
import pathlib, socket, sys, threading, time
sys.path.insert(0, {str(HERE)!r})
import relay
class Broken:
    def feed(self, way, data):
        if way == 'C':
            {broken}
        return data
rec = pathlib.Path({tmp!r}) / 'wire.jsonl'
srv = socket.create_server(('127.0.0.1', 4000))
def chatter():
    c, _ = srv.accept()
    try:
        while True:
            c.sendall(b'more'); time.sleep(0.02)
    except OSError:
        pass
threading.Thread(target=chatter, daemon=True).start()
with relay.Relay(('127.0.0.1', 4001), ('127.0.0.1', 4000), rec, Broken) as r:
    s = socket.create_connection(('127.0.0.1', 4001), timeout=5)
    assert s.recv(4)
    s.sendall(b'x')
    end = time.monotonic() + 3
    try:
        while s.recv(1024):
            assert time.monotonic() < end, 'the other direction runs on'
    except ConnectionError:
        pass
assert r.failed
assert 'filter failed' in rec.read_text()
"""
                p = _in_netns_cmd(code)
                self.assertEqual(p.returncode, 0, p.stderr + p.stdout)


if __name__ == "__main__":
    unittest.main()
