#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host tests for usb_probe.py against a fake sysfs tree. Run: python3 -I tools/unoq/test_usb_probe.py"""

import errno
import importlib.util
import os
import queue
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PROBE = os.path.join(HERE, "usb_probe.py")
UDC = "sys/class/udc/4e00000.usb"
FILES = {
    UDC + "/state": "not attached",
    UDC + "/current_speed": "UNKNOWN",
    UDC + "/soft_connect": "",
    "sys/class/typec/port0/data_role": "host [device]",
    "sys/class/typec/port0/power_operation_mode": "default",
    "sys/class/usb_role/4e00000.usb-role-switch/role": "device",
}


def load():
    spec = importlib.util.spec_from_file_location("usb_probe", PROBE)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.root = os.path.join(self.tmp, "root")
        for rel, val in FILES.items():
            self.put(rel, val)
        self.procs = []

    def tearDown(self):
        for p in self.procs:
            if p.poll() is None:
                p.kill()
            p.wait()
            p.stdout.close()
            p.stderr.close()
        shutil.rmtree(self.tmp)

    def put(self, rel, val):
        path = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path + ".new", "w") as f:
            f.write(val + "\n")
        os.replace(path + ".new", path)

    def soft_connect(self):
        with open(os.path.join(self.root, UDC, "soft_connect")) as f:
            return f.read().strip()

    def run_probe(self, *args, **kw):
        return subprocess.run([sys.executable, "-I", PROBE, "--root", self.root, *args],
                              capture_output=True, text=True, timeout=30, **kw)

    def start(self, *args):
        p = subprocess.Popen([sys.executable, "-I", PROBE, "--root", self.root, *args],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.procs.append(p)
        p.lines = queue.Queue()
        p.seen = []

        def pump():
            try:
                for line in p.stdout:
                    p.lines.put(line.rstrip("\n"))
            except ValueError:
                pass

        p.pump = threading.Thread(target=pump, daemon=True)
        p.pump.start()
        return p

    def wait_line(self, p, text):
        end = time.monotonic() + 15
        while time.monotonic() < end:
            try:
                line = p.lines.get(timeout=0.1)
            except queue.Empty:
                continue
            p.seen.append(line)
            if text in line:
                return line
        self.fail("no line with %r; got %r" % (text, p.seen))

    def finish(self, p):
        p.wait(timeout=15)
        p.pump.join(timeout=5)
        while not p.lines.empty():
            p.seen.append(p.lines.get())
        return "\n".join(p.seen)


def writes(out):
    return [ln.split("soft_connect <- ")[1].split()[0] for ln in out.splitlines() if "soft_connect <- " in ln]


class ReadOnly(Base):
    def test_change_detection_and_summary(self):
        p = self.start("--seconds", "2")
        start = self.wait_line(p, "start")
        for want in ('state="not attached"', 'current_speed="UNKNOWN"', 'data_role="host [device]"',
                     'power_operation_mode="default"', 'usb_role="device"'):
            self.assertIn(want, start)
        self.put(UDC + "/state", "default")
        self.wait_line(p, "state: not attached -> default")
        self.put(UDC + "/state", "configured")
        self.wait_line(p, "state: default -> configured")
        self.put(UDC + "/current_speed", "high-speed")
        self.wait_line(p, "current_speed: UNKNOWN -> high-speed")
        out = self.finish(p)
        self.assertEqual(p.returncode, 0)
        self.assertIn("summary: changes state=2 current_speed=1 data_role=0", out)
        self.assertIn("summary: longest gap between two polls", out)
        self.assertEqual(self.soft_connect(), "", "the default mode must not write")

    def test_line_has_wall_clock_and_monotonic(self):
        r = self.run_probe("--seconds", "0.1")
        self.assertRegex(r.stdout.splitlines()[0], r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}\S* +\d+\.\d{3} start ")

    def test_heartbeat(self):
        r = self.run_probe("--seconds", "0.5", "--heartbeat", "0.1")
        self.assertGreaterEqual(r.stdout.count(" heartbeat"), 3)

    def test_missing_and_vanishing_files(self):
        shutil.rmtree(os.path.join(self.root, "sys/class/typec"))
        shutil.rmtree(os.path.join(self.root, "sys/class/usb_role"))
        p = self.start("--seconds", "1.5")
        start = self.wait_line(p, "start")
        self.assertIn('data_role="n/a"', start)
        self.assertIn('usb_role="n/a"', start)
        os.remove(os.path.join(self.root, UDC, "state"))
        self.wait_line(p, "state: not attached -> n/a")
        self.finish(p)
        self.assertEqual(p.returncode, 0)

    def test_from_stdin(self):
        with open(PROBE) as f:
            r = subprocess.run([sys.executable, "-I", "-", "--root", self.root, "--seconds", "0.1"],
                               stdin=f, capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("summary:", r.stdout)

    def test_out_file_and_refusal_to_overwrite(self):
        out = os.path.join(self.tmp, "log.txt")
        r = self.run_probe("--seconds", "0.1", "--out", out)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(out) as f:
            first = f.read()
        self.assertEqual(first, r.stdout)
        r = self.run_probe("--seconds", "0.1", "--out", out, "--toggle", "50,50", "--toggle-delay", "0")
        self.assertEqual(r.returncode, 2)
        self.assertIn("exists", r.stderr)
        self.assertEqual(self.soft_connect(), "", "nothing may be written after a refusal")
        with open(out) as f:
            self.assertEqual(f.read(), first)

    def test_out_line_is_on_disk_while_running(self):
        out = os.path.join(self.tmp, "log.txt")
        p = self.start("--seconds", "30", "--heartbeat", "0", "--out", out)
        self.wait_line(p, " start ")
        with open(out) as f:
            self.assertIn(" start ", f.read())

    def test_no_udc_and_two_udcs(self):
        os.makedirs(os.path.join(self.root, "sys/class/udc/other.usb"))
        r = self.run_probe("--seconds", "0.1")
        self.assertEqual(r.returncode, 2)
        self.assertIn("more than one UDC", r.stderr)
        shutil.rmtree(os.path.join(self.root, "sys/class/udc"))
        r = self.run_probe("--seconds", "0.1")
        self.assertEqual(r.returncode, 2)
        self.assertIn("no UDC", r.stderr)

    def test_bad_arguments(self):
        for bad in (["--toggle", "100"], ["--toggle", "0,100"], ["--interval-ms", "0"], ["--seconds", "-1"]):
            self.assertEqual(self.run_probe(*bad).returncode, 2, bad)


class Toggle(Base):
    def test_order_and_final_connect(self):
        r = self.run_probe("--seconds", "1", "--toggle", "100,150", "--toggle-delay", "0.1")
        self.assertEqual(r.returncode, 0, r.stderr)
        w = writes(r.stdout)
        self.assertGreaterEqual(len(w), 5)
        self.assertEqual(w[0], "disconnect")
        for i, value in enumerate(w[:-1]):
            self.assertEqual(value, "disconnect" if i % 2 == 0 else "connect", w)
        self.assertEqual(w[-1], "connect")
        self.assertEqual(self.soft_connect(), "connect")

    def test_missing_soft_connect_fails_before_start(self):
        os.remove(os.path.join(self.root, UDC, "soft_connect"))
        out = os.path.join(self.tmp, "log.txt")
        r = self.run_probe("--toggle", "100,100", "--out", out)
        self.assertEqual(r.returncode, 2)
        self.assertIn("soft_connect", r.stderr)
        self.assertNotIn("start", r.stdout)
        self.assertFalse(os.path.exists(out))

    def signal_case(self, sig):
        p = self.start("--toggle", "60000,60000", "--toggle-delay", "0")
        self.wait_line(p, "soft_connect <- disconnect")
        self.assertEqual(self.soft_connect(), "disconnect")
        p.send_signal(sig)
        out = self.finish(p)
        self.assertEqual(p.returncode, 0)
        self.assertEqual(self.soft_connect(), "connect")
        self.assertEqual(writes(out), ["disconnect", "connect"])
        self.assertIn("summary:", out)

    def test_sigterm(self):
        self.signal_case(signal.SIGTERM)

    def test_sigint(self):
        self.signal_case(signal.SIGINT)

    def test_sighup(self):
        self.signal_case(signal.SIGHUP)

    def test_stdout_gone_still_connects(self):
        p = subprocess.Popen([sys.executable, "-I", PROBE, "--root", self.root, "--toggle", "50,50",
                              "--toggle-delay", "0.2", "--heartbeat", "0.05"],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.procs.append(p)
        p.stdout.readline()
        p.stdout.close()
        p.wait(timeout=15)
        self.assertEqual(self.soft_connect(), "connect")

    def test_stdout_gone_with_out_keeps_logging(self):
        out = os.path.join(self.tmp, "log.txt")
        p = subprocess.Popen([sys.executable, "-I", PROBE, "--root", self.root, "--seconds", "1.5", "--heartbeat", "0.05",
                              "--out", out], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.procs.append(p)
        p.stdout.readline()
        p.stdout.close()
        time.sleep(0.3)
        self.put(UDC + "/state", "default")
        self.assertEqual(p.wait(timeout=15), 0)
        self.assertEqual(p.stderr.read(), "")
        with open(out) as f:
            text = f.read()
        self.assertIn("state: not attached -> default", text)
        self.assertIn("summary:", text)

    def test_unread_full_pipe_and_sigterm_still_connects(self):
        rd, wr = os.pipe()
        try:
            os.set_blocking(wr, False)
            for chunk in (b"x" * 4096, b"x"):
                try:
                    while True:
                        os.write(wr, chunk)
                except BlockingIOError:
                    pass
            os.set_blocking(wr, True)
            p = subprocess.Popen([sys.executable, "-I", PROBE, "--root", self.root, "--toggle", "60000,60000",
                                  "--toggle-delay", "0"], stdout=wr, stderr=wr)
            try:
                end = time.monotonic() + 10
                while self.soft_connect() != "disconnect" and time.monotonic() < end:
                    time.sleep(0.02)
                self.assertEqual(self.soft_connect(), "disconnect")
                p.send_signal(signal.SIGTERM)
                self.assertEqual(p.wait(timeout=10), 0)
                self.assertEqual(self.soft_connect(), "connect")
                self.assertTrue(os.get_blocking(wr), "the shared descriptor flags must be untouched")
            finally:
                if p.poll() is None:
                    p.kill()
                    p.wait()
        finally:
            os.close(rd)
            os.close(wr)


class InProcess(Base):
    def setUp(self):
        super().setUp()
        self.mod = load()
        self.old = {s: signal.getsignal(s) for s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)}
        self.written = []
        self.log = os.path.join(self.tmp, "log.txt")

    def tearDown(self):
        for s, h in self.old.items():
            signal.signal(s, h)
        super().tearDown()

    def run_main(self, *args):
        real = sys.stdout, sys.stderr
        self.errors = os.path.join(self.tmp, "stderr.txt")
        with open(os.devnull, "w") as null, open(self.errors, "w") as err:
            sys.stdout, sys.stderr = null, err
            try:
                return self.mod.main(["--root", self.root, "--out", self.log, *args])
            finally:
                sys.stdout, sys.stderr = real

    def test_exception_in_the_loop_still_connects(self):
        def write(path, value):
            self.written.append(value)

        def boom(*_):
            raise RuntimeError("boom")

        self.mod.write_soft_connect = write
        real_sleep = time.sleep
        self.mod.time.sleep = boom
        try:
            with self.assertRaises(RuntimeError):
                self.run_main("--toggle", "100,100", "--toggle-delay", "0")
        finally:
            self.mod.time.sleep = real_sleep
        self.assertEqual(self.written[-1], "connect")

    def test_failed_disconnect_still_connects(self):
        def write(path, value):
            self.written.append(value)
            if value == "disconnect":
                raise OSError(errno.EOPNOTSUPP, "not supported")

        self.mod.write_soft_connect = write
        self.assertEqual(self.run_main("--seconds", "1", "--toggle", "100,100", "--toggle-delay", "0"), 1)
        self.assertEqual(self.written, ["disconnect", "connect"])

    def test_connect_busy_means_already_connected(self):
        def write(path, value):
            raise OSError(errno.EBUSY, "busy")

        self.mod.write_soft_connect = write
        self.assertEqual(self.run_main("--seconds", "0.1", "--toggle", "100,100", "--toggle-delay", "60"), 0)
        with open(self.log) as f:
            self.assertIn("already connected", f.read())

    def test_failed_final_connect_is_reported(self):
        def write(path, value):
            raise OSError(errno.EIO, "io")

        self.mod.write_soft_connect = write
        self.assertEqual(self.run_main("--seconds", "0.1", "--toggle", "100,100", "--toggle-delay", "60"), 1)
        with open(self.log) as f:
            self.assertIn("FAILED", f.read())

    def with_fsync(self, fsync, *args):
        real = os.fsync
        self.mod.os.fsync = fsync
        try:
            return self.run_main("--heartbeat", "0", *args)
        finally:
            self.mod.os.fsync = real

    def disk_full_after(self, full):
        def fsync(fd):
            if full():
                raise OSError(errno.ENOSPC, "disk full")

        self.mod.write_soft_connect = lambda path, value: self.written.append(value)
        with self.assertRaises(OSError):
            self.with_fsync(fsync, "--seconds", "5", "--toggle", "50,50", "--toggle-delay", "0")
        self.assertEqual(self.written[-1:], ["connect"], self.written)

    def test_disk_full_on_the_disconnect_line_still_connects(self):
        self.disk_full_after(lambda: "disconnect" in self.written)
        self.assertEqual(self.written, ["disconnect", "connect"])

    def test_disk_full_after_n_lines_still_connects(self):
        for n in (2, 3, 4, 6):
            with self.subTest(n=n):
                self.written = []
                self.log = os.path.join(self.tmp, "log%d.txt" % n)
                calls = []

                def full(n=n, calls=calls):
                    calls.append(1)
                    return len(calls) > n

                self.disk_full_after(full)

    def test_failed_final_connect_is_on_stderr_even_if_the_log_fails(self):
        failed = []

        def write(path, value):
            failed.append(value)
            raise OSError(errno.EIO, "io")

        def fsync(fd):
            if failed:
                raise OSError(errno.ENOSPC, "disk full")

        self.mod.write_soft_connect = write
        with self.assertRaises(OSError):
            self.with_fsync(fsync, "--seconds", "0.1", "--toggle", "100,100", "--toggle-delay", "60")
        with open(self.errors) as f:
            self.assertIn("final connect FAILED", f.read())

    def test_every_line_is_flushed_and_synced(self):
        synced = set()

        def fsync(fd):
            info = os.fstat(fd)
            if stat.S_ISREG(info.st_mode):
                synced.add(info.st_size)

        self.assertEqual(self.with_fsync(fsync, "--seconds", "0.1"), 0)
        ends, total = set(), 0
        with open(self.log, "rb") as f:
            for line in f:
                total += len(line)
                ends.add(total)
        self.assertGreaterEqual(len(ends), 3)
        self.assertEqual(ends - synced, set(), "lines not on disk at fsync time")


if __name__ == "__main__":
    unittest.main()
