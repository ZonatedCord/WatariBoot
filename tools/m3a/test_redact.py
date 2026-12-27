#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The serial device name carries the target's serial number: no host script prints it when the proxy cannot be opened.
Run: python3 -I tools/m3a/test_redact.py. No device and no m1n1: each script runs against a fake m1n1 package whose
UartInterface fails the way pyserial does, with the device name in the message."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FAILED = []
NAMES = ("/dev/serial/by-id/usb-X_m1n1_SECRETSN01-if00", "/dev/serial/by-path/pci-0000:00:14.0-usb-0:SECRETSN01:1.0",
         "/dev/cu.usbmodemSECRETSN011")


def check(cond, msg):
    print(("ok   " if cond else "FAIL ") + msg)
    if not cond:
        FAILED.append(msg)


# On Linux the loader refuses this bundle (no native dump tools) before it opens the port: run it as on the Mac.
AS_MAC = ["-c", "import platform, runpy, sys; platform.system = lambda: 'Darwin'; sys.argv = sys.argv[1:]; "
                "runpy.run_path(sys.argv[0], run_name='__main__')"]

with tempfile.TemporaryDirectory() as tmp:
    pkg = os.path.join(tmp, "m1n1")
    os.makedirs(pkg)
    for name, body in (("__init__.py", ""),
                       ("proxy.py", "import os\nclass UartError(RuntimeError):\n    pass\ndef UartInterface():\n"
                                    "    raise OSError('could not open port %s: busy' % os.environ['M1N1DEVICE'])\n"
                                    "M1N1Proxy = GUARD = None\n"),
                       ("proxyutils.py", "ProxyUtils = bootstrap_port = None\n"),
                       ("sysreg.py", "DAIF = None\n")):
        with open(os.path.join(pkg, name), "w") as f:
            f.write(body)
    # a minimal bundle for the loader: rung L0 opens the proxy before it reads the bundle
    scripts = [("ehw2.py", []), ("ehw3.py", ["--ctl", "1"]), ("ehw4.py", []), ("usbport.py", ["--ctl", "1"]), ("idregs.py", []),
               ("hacr_probe.py", []), ("watari-load.py", ["--rung", "L0", "--m1n1", tmp, "--bundle", tmp])]
    for script, args in scripts:
        for dev in NAMES:
            env = dict(os.environ, M1N1DEVICE=dev, PYTHONPATH=tmp, PYTHONDONTWRITEBYTECODE="1")
            r = subprocess.run([sys.executable] + (AS_MAC if script == "watari-load.py" else []) + [os.path.join(HERE, script)] + args, capture_output=True, text=True, env=env,
                               cwd=tmp, timeout=60)
            text = r.stdout + r.stderr
            check(r.returncode != 0 and "SECRETSN01" not in text and "<redacted>" in text and "could not open port" in text,
                  "%s redacts %s: exit %d, %s" % (script, dev.rsplit("/", 1)[0], r.returncode, text.strip()[-160:]))

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
