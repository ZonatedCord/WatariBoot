# SPDX-License-Identifier: MIT
"""Real PMGR data of the M1 (t8103, j293) behind the USB clock-gates, read from the machine on M3a day 6 (failure F-54).
Loaded by path by test_ehw2.py, test_ehw3.py and test_usb_power.py."""
# id: (name, virtual, parent ids, PS register address or None for a virtual device)
DEVICES = {
    260: ("ATC0_USB", False, (258, 221), 0x23d280098),
    345: ("ATC0-USB-AUD-V", True, (294, 0), None),
    258: ("ATC0_USB_AON", False, (0, 0), 0x23d280088),
    221: ("ATC0_COMMON", False, (0, 0), 0x23b700420),
    294: ("USB-AUDIO-V", True, (0, 0), None),
    261: ("ATC1_USB", False, (259, 226), 0x23d2800a0),
    346: ("ATC1-USB-AUD-V", True, (294, 0), None),
    259: ("ATC1_USB_AON", False, (0, 0), 0x23d280090),
    226: ("ATC1_COMMON", False, (0, 0), 0x23b700448),
    322: ("ATC0-USB-DART", True, (260, 0), None),
    323: ("ATC1-USB-DART", True, (261, 0), None),
}
CLOCK_GATES = {"usb-drd0": [260, 345], "usb-drd1": [261, 346], "dart-usb0": [322, 322], "dart-usb1": [323, 323]}
PMGR0, PMGR1 = 0x23b700000, 0x23d280000


def table(drop=(), change=None, extra=()):
    """(devices, ps_entries) as PMGR table rows: devices [(id, name, flags, parents, psidx, addr_off)], ps_entries [(ridx, roff)].
    `change` {id: (name, virtual, parents, address)} replaces devices; `extra` [(id, ...)] appends rows (duplicates allowed)."""
    devs = [(1, "ANS2", 0, (0, 0), 0, 2)]
    ps = [(0, 0x3e0)]
    rows = [(i, (change or {}).get(i, d)) for i, d in DEVICES.items() if i not in drop]
    for i, (name, virt, parents, addr) in rows + [(e[0], e[1:]) for e in extra]:
        psidx = 0
        if not virt:
            psidx = 200                  # no usable PS register
            if addr is not None:
                psidx = len(ps)
                ps.append((1, addr - PMGR1) if addr >= PMGR1 else (0, addr - PMGR0))
        devs.append((i, name, 0x10 if virt else 0, parents, psidx, 0))
    return devs, ps
