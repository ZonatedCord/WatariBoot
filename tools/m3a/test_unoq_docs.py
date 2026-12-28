#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Checks of the board documents (m3a-host-unoq.md, m3a-board-claude-brief.md): the env.sh they give really activates the
venv and logs a command with its exit code (run in bash, scratch HOME), and the rules that must not be lost are there.
Run: python3 -I tools/m3a/test_unoq_docs.py"""
import glob
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
PROC = os.path.join(HERE, "..", "..", "docs", "procedures")
FAILED = []


def check(cond, msg):
    print(("ok   " if cond else "FAIL ") + msg)
    if not cond:
        FAILED.append(msg)


host = open(os.path.join(PROC, "m3a-host-unoq.md")).read()
brief = open(os.path.join(PROC, "m3a-board-claude-brief.md")).read()
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unoq", "board-env.sh")) as f:
    env_sh = f.read()

with tempfile.TemporaryDirectory() as tmp:
    base = os.path.join(tmp, "WatariBoot-host")
    os.makedirs(base)
    with open(os.path.join(base, "env.sh"), "w") as f:
        f.write(env_sh)

    def bash(cmd):
        return subprocess.run(["bash", "-c", "source %s/env.sh; %s" % (base, cmd)], capture_output=True, text=True,
                              env={"HOME": tmp, "PATH": "/usr/bin:/bin"})

    r = bash("echo $PATH")
    check(r.returncode == 0, "env.sh works before the venv exists: %s" % r.stderr[-200:])
    os.makedirs(os.path.join(base, "venv", "bin"))
    with open(os.path.join(base, "venv", "bin", "activate"), "w") as f:
        f.write('PATH="%s/venv/bin:$PATH"\n' % base)
    r = bash("echo $PATH")
    check(r.stdout.startswith(base + "/venv/bin:"), "env.sh activates the venv when it is there: %s" % r.stdout.strip())
    r = bash("logged step-x sh -c 'echo out; echo err >&2; exit 3'")
    logs = glob.glob(os.path.join(base, "work", "photos", "*-step-x.txt"))
    text = open(logs[0]).read() if logs else ""
    check(len(logs) == 1 and "out" in text and "err" in text and "exit=3" in text and "exit=3" in r.stdout,
          "logged keeps output, errors and the exit code in a timestamped file: %r %s" % (text, r.stderr[-200:]))

# every command of the brief that opens the proxy outside monday.py goes through `logged`
loose = [c for c in re.findall(r"`([^`\n]*(?:watari-load|ehw3|ehw4|usbport)[^`\n]*\.py[^`\n]*)`", brief)
         if "--" in c and not c.startswith("logged ")]
check(not loose, "brief: every direct command is logged: %s" % loose)
for name, doc in (("host doc", host), ("brief", brief)):
    check("left port nearest the hinge" in doc and "blue USB-A" in doc and "controller 1 is not the proxy port" in doc,
          "%s: the wiring names the M1 port and asks for the G1 check" % name)
for needle, what in (("RAMDISK PLAN: winram.img: 748683264 bytes", "the RAMDISK PLAN line"), ("13ee6f507d75752e", "the image hash"),
                     ("setup-media image, sha256 13ee6f507d75752e", "the image-ok note"), ("still run the 20-minute soak", "the driver page rule"),
                     ("no second Windows jump", "no second jump"), ("Nobody touches the M1 until the last photo", "hands off"),
                     ("Video", "video"), ("kboot_boot", "video from the jump"), ("by-id", "the serial number warning"),
                     ("USB G4 and G5", "not on this day"), ("m3a-usb-ladder.md", "the ladder procedure"), ("**two** yeses", "two consents for the ladder"),
                     ("**You delete nothing yourself.**", "Claude deletes nothing"), ("D-3", "D-3"), ("D-4", "D-4")):
    check(needle in brief, "brief: %s" % what)

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
