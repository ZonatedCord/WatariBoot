#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Watch the USB device side of an Arduino UNO Q while it is plugged into a port under test.

Runs on the board, stdlib only; can be piped: python3 - ARGS < usb_probe.py
The default mode only reads sysfs. --toggle writes to the UDC's soft_connect (root). It writes "connect" last on a normal end,
on SIGINT, SIGTERM and SIGHUP, and on exceptions; it cannot do so after SIGKILL, SIGQUIT or a power loss.
See docs/procedures/unoq-usb-probe.md.
"""

import argparse
import datetime
import errno
import glob
import os
import queue
import signal
import sys
import threading
import time

FIELDS = ("state", "current_speed", "data_role", "power_operation_mode", "usb_role")


class Stop:
    requested = False


def request_stop(signum, frame):
    Stop.requested = True


def install_signals():
    Stop.requested = False
    signal.signal(signal.SIGTERM, request_stop)
    for sig in (signal.SIGINT, signal.SIGHUP):
        if signal.getsignal(sig) != signal.SIG_IGN:  # keep what nohup or a background shell set
            signal.signal(sig, request_stop)


def read_value(path):
    if path is None:
        return "n/a"
    try:
        with open(path, errors="replace") as f:
            return f.read().strip() or "n/a"
    except OSError:
        return "n/a"


def write_soft_connect(path, value):
    with open(path, "w") as f:
        f.write(value)


def write_all(fd, data):
    while data:
        data = data[os.write(fd, data):]


def warn(text):
    """Message on stderr that cannot hang the probe, even if stderr is a pipe nobody reads."""

    def run():
        try:
            write_all(sys.stderr.fileno(), ("usb_probe: %s\n" % text).encode())
        except (OSError, ValueError):
            pass

    t = threading.Thread(target=run, daemon=True)
    t.start()
    t.join(2)


class Stdout:
    """A thread writes stdout, so a reader that stops reading cannot block the probe: lines are dropped once the queue is full.
    The descriptor's flags are left alone (a terminal is shared with the shell)."""

    def __init__(self, on_gone):
        self.fd = sys.stdout.fileno()
        self.on_gone = on_gone
        self.lines = queue.Queue(maxsize=1000)
        self.dropped = 0
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        while True:
            line = self.lines.get()
            if line is None:
                return
            try:
                write_all(self.fd, line.encode())
            except OSError:  # SSH session gone
                self.on_gone()
                return

    def put(self, line):
        try:
            self.lines.put_nowait(line)
        except queue.Full:
            self.dropped += 1

    def close(self):
        self.put(None)
        self.thread.join(2)  # a blocked writer is abandoned (daemon thread)


class Log:
    def __init__(self, out_path):
        self.start = time.monotonic()
        self.out = None
        if out_path:
            self.out = open(out_path, "x")
            try:  # make the new file name itself survive a power loss
                fd = os.open(os.path.dirname(os.path.abspath(out_path)), os.O_RDONLY)
                try:
                    os.fsync(fd)
                finally:
                    os.close(fd)
            except OSError:
                pass
        self.stdout = Stdout(self.stdout_gone)

    def stdout_gone(self):
        if not self.out:
            Stop.requested = True  # nobody can see anything any more

    def __call__(self, text):
        now = datetime.datetime.now().astimezone().isoformat(timespec="milliseconds")
        line = "%s %10.3f %s\n" % (now, time.monotonic() - self.start, text)
        try:
            if self.out:
                self.out.write(line)
                self.out.flush()
                os.fsync(self.out.fileno())
        finally:
            self.stdout.put(line)  # still shown if the disk is full

    def close(self):
        self.stdout.close()
        if self.out:
            self.out.close()


def non_negative(text):
    value = float(text)
    if value < 0:
        raise argparse.ArgumentTypeError("must be >= 0")
    return value


def positive(text):
    value = float(text)
    if value <= 0:
        raise argparse.ArgumentTypeError("must be > 0")
    return value


def on_off(text):
    try:
        on, off = (int(x) for x in text.split(","))
    except ValueError:
        raise argparse.ArgumentTypeError("want ON_MS,OFF_MS")
    if on <= 0 or off <= 0:
        raise argparse.ArgumentTypeError("both times must be > 0")
    return on / 1000, off / 1000


def parse(argv):
    p = argparse.ArgumentParser(prog="usb_probe.py", description="Watch the UDC and Type-C state in sysfs.")
    p.add_argument("--seconds", type=non_negative, default=0, help="run time; 0 = until Ctrl-C (default)")
    p.add_argument("--interval-ms", type=positive, default=2, help="poll interval (default 2)")
    p.add_argument("--heartbeat", type=non_negative, default=5, help="seconds between heartbeat lines; 0 = none")
    p.add_argument("--out", help="also write the lines to this new file, fsync after each")
    p.add_argument("--root", default="/", help="replaces / (for tests)")
    p.add_argument("--toggle", type=on_off, metavar="ON_MS,OFF_MS",
                   help="soft disconnect for OFF_MS, connect for ON_MS, repeat (needs root)")
    p.add_argument("--toggle-delay", type=non_negative, default=10, help="seconds before the first write (default 10)")
    return p.parse_args(argv)


def main(argv=None):
    args = parse(argv)

    def fail(msg):
        print("usb_probe: " + msg, file=sys.stderr)
        return 2

    udcs = sorted(glob.glob(os.path.join(glob.escape(args.root), "sys/class/udc/*")))
    if not udcs:
        return fail("no UDC under sys/class/udc: nothing to watch")
    if len(udcs) > 1:
        return fail("more than one UDC: " + ", ".join(os.path.basename(u) for u in udcs))
    udc = udcs[0]
    soft = os.path.join(udc, "soft_connect")
    if args.toggle:
        if os.path.realpath(args.root) == "/" and os.geteuid() != 0:
            return fail("--toggle writes soft_connect and needs root (use sudo)")
        if not os.path.isfile(soft):
            return fail("--toggle: no soft_connect in " + udc)

    roles = sorted(glob.glob(os.path.join(glob.escape(args.root), "sys/class/usb_role/*/role")))
    port0 = os.path.join(args.root, "sys/class/typec/port0")
    paths = {
        "state": os.path.join(udc, "state"),
        "current_speed": os.path.join(udc, "current_speed"),
        "data_role": os.path.join(port0, "data_role"),
        "power_operation_mode": os.path.join(port0, "power_operation_mode"),
        "usb_role": roles[0] if roles else None,
    }

    install_signals()  # before the first write
    try:
        log = Log(args.out)
    except FileExistsError:
        return fail("--out: %s exists, will not overwrite it" % args.out)
    except OSError as e:
        return fail("--out: %s" % e)

    status = 0

    def soft_write(value, final=False):
        """Write first, then log: a failing log must not stop a write. True when the wanted state is reached."""
        try:
            write_soft_connect(soft, value)
        except OSError as e:
            if value == "connect" and e.errno == errno.EBUSY:
                log("soft_connect <- connect (EBUSY: already connected)")
                return True
            if final:
                warn("the final connect FAILED (%s); reboot the board to restore USB" % e)
            log("soft_connect <- %s FAILED: %s" % (value, e))
            return False
        log("soft_connect <- %s" % value)
        return True

    counts = dict.fromkeys(FIELDS, 0)
    polls = 0
    longest = 0.0
    try:
        values = {f: read_value(paths[f]) for f in FIELDS}
        log("start udc=%s %s" % (os.path.basename(udc), " ".join('%s="%s"' % (f, values[f]) for f in FIELDS)))
        begin = last_poll = time.monotonic()
        next_beat = begin + args.heartbeat
        next_toggle = begin + args.toggle_delay
        connected = True
        while not Stop.requested:
            now = time.monotonic()
            if args.seconds and now - begin >= args.seconds:
                break
            longest = max(longest, now - last_poll)
            last_poll = now
            polls += 1
            for field in FIELDS:
                new = read_value(paths[field])
                if new != values[field]:
                    log("%s: %s -> %s" % (field, values[field], new))
                    values[field] = new
                    counts[field] += 1
            if args.heartbeat and now >= next_beat:
                log("heartbeat state=%s" % values["state"])
                next_beat = now + args.heartbeat
            if args.toggle and now >= next_toggle and not Stop.requested:
                connected = not connected
                if not soft_write("connect" if connected else "disconnect"):
                    status = 1
                    break
                next_toggle = time.monotonic() + args.toggle[0 if connected else 1]
            time.sleep(args.interval_ms / 1000)
    finally:
        try:
            if args.toggle:
                # first thing on every way out; a failed log line must not skip it
                if not soft_write("connect", final=True):
                    status = 1
            log("summary: changes " + " ".join("%s=%d" % (f, counts[f]) for f in FIELDS))
            if log.stdout.dropped:
                log("summary: %d lines not shown on stdout (reader too slow)" % log.stdout.dropped)
            log("summary: longest gap between two polls %.1f ms over %d polls (shorter states can be missed)"
                % (longest * 1000, polls))
        finally:
            log.close()
    return status


if __name__ == "__main__":
    sys.exit(main())
