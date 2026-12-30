#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Print which USB controller of the M1 carries this m1n1 proxy cable (0 or 1).

One read-only proxy query. It does not import m1n1.setup, which writes to the PMU. The registers read by ehw3.py
look the same on both controllers in device mode, so they cannot tell the proxy port apart (M1, 2026-12-29).
Needs M1N1DEVICE and the m1n1 proxyclient on PYTHONPATH, as the other host tools do.
Exit: 0 the cable is on controller 0 (controller 1 is free for the stick), 3 any other answer.
"""
import sys

IODEV_USB0 = 4   # m1n1: the USB gadget consoles start here, one per controller


def controller(iodev):
    """m1n1 iodev number -> USB controller, or None when the proxy is not on USB controller 0 or 1."""
    return iodev - IODEV_USB0 if iodev in (IODEV_USB0, IODEV_USB0 + 1) else None


def main():
    from m1n1.proxy import M1N1Proxy, UartInterface
    n = int(M1N1Proxy(UartInterface(), debug=False).iodev_whoami())
    ctl = controller(n)
    print(f"proxy cable: iodev {n} -> USB controller {'UNKNOWN' if ctl is None else ctl}")
    if ctl == 0:
        print("OK: controller 1 is free for the stick")
        return 0
    print("STOP: the proxy cable is not on controller 0; move the cable, not the number")
    return 3


if __name__ == "__main__":
    sys.exit(main())
