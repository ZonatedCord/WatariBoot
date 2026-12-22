<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): read the USB port state (PHY, pipehandler, CD3217) from the host tool

**Status:** decided by Marco, 2026-12-22, in chat (D-1 of `docs/procedures/m3a-day7.md`): amend the rule and prepare the tool. **It is not a permission to run it on the M1**: every run, PHY reads included, needs Marco's own yes that day, plus the standing conditions of a hardware day.

**Source tags.** "reviewer" = facts read by the independent reviewer on 2026-12-22, not by the author, from: Linux `t8103.dtsi`, `t8103-jxxx.dtsi`, `drivers/i2c/busses/i2c-pasemi-core.c`, `drivers/usb/typec/tipd/core.c`, `drivers/usb/typec/tipd/tps6598x.h`, `drivers/phy/apple/atc.c`; m1n1 `src/i2c.c`, `src/tps6598x.c`, `src/usb.c`, `proxyclient/m1n1/hw/i2c.py`. "ioreg" = the device tree of the M1 (the build Mac), read on 2026-12-22.

## Context
F-56: at G2 the DWC3 in host mode shows no device on its root ports. Three causes cannot be told apart without the port's state: no 5 V, wrong data role, USB2 PHY still set up for device mode. Until now `docs/design/watari-usb/PRD.md` and `tools/m3a/README.md` excluded PHY power-up registers and any I2C access.

## Decision
`tools/m3a/usbport.py`, on the host, through the m1n1 proxy, before the jump, may:

**(a) Read** these MMIO words of one port (N = 0, 1; the N = 1 address is the N = 0 one + 0x1_8000_0000):

| Block | ATC0 address | Words |
|---|---|---|
| USB2 PHY | 0x3_82a9_0000 | +0x00 USBCTL, +0x04 CTL, +0x08 SIG (host signals), +0x1c MISCTUNE |
| Pipehandler | 0x3_82a8_4000 | +0x0c MUX_CTRL, +0x1c AON_GEN, +0x20 NONSELECTED_OVERRIDE |

Bases [verified: `re/m3b-usb-display-windows.md` 2.2; the PHY one is also reg[0] of ADT `atc-phy<N>` (ioreg)]. The tool refuses a PHY address that no `atc-phy<N>` or `usb-drd<N>` reg entry covers. PHY offsets [verified: `re/m3b-inherited-state.md` 4.2, the words m1n1 `usb_init` writes]; PHY register names [hypothesis: as `atc.c`, not checked]. Power first: every clock-gate of `atc-phy<N>` and `usb-drd<N>` and the domains `atc<N>_common`, `_usb`, `_usb_aon` read ACTIVE.

**(b) Read**, only with the explicit option `--cd3217`, these status registers of the CD3217 of the port (I2C0; port 0 = 0x38, port 1 = 0x3f [verified: ioreg; reviewer, Linux `t8103-jxxx.dtsi`]). The tool finds the HPM under i2c0's `usbc,manager` child by compatible `usbc,cd3217` and `rid`, and refuses if `hpm-iic-addr` is absent or differs:

| Register | Address | Bytes |
|---|---|---|
| MODE | 0x03 | 4 |
| SYSTEM_POWER_STATE | 0x20 | 1 |
| STATUS (plug, power role, data role, VBUS) | 0x1a | 8 |
| POWER_STATUS | 0x3f | 2 |
| DATA_STATUS | 0x5f | 4 |

Register addresses and the leading length byte [verified: reviewer, Linux `drivers/usb/typec/tipd/core.c`, m1n1 `src/tps6598x.c`]. A register is accepted only if the length byte is not 255 and at least 4 (MODE), 1 (SYSTEM_POWER_STATE), 4 (STATUS, what Linux reads), 2 (POWER_STATUS), 4 (DATA_STATUS), and MODE is `APP `; otherwise the raw bytes are printed, nothing is decoded, no further register is read and the tool exits 3. A read is assumed to clear nothing in the chip [hypothesis].

What the fields say about "does the port supply 5 V" (field positions and value names [hypothesis] unless tagged):

| Field | Values | Meaning for 5 V |
|---|---|---|
| STATUS bits 9:8, PP_5V0 | 0 off, 1 fault, 2 out, 3 in | 2: yes, the chip's own 5 V switch supplies the port. 0 or 1: this switch does not; another path is not excluded |
| STATUS bits 21:20, VBUS (a code, not volts) | 0 vSafe0V, 1 vSafe5V [verified: reviewer, `tipd/tps6598x.h`], 2 PD voltage, 3 fault | 1: VBUS has 5 V, from whichever side; with STATUS bit 5 (power role) = sink it comes from the other side. 0: no voltage shown |
| DATA_STATUS bit 7, data role | 1 device [verified: reviewer, `tipd/tps6598x.h`], 0 host | nothing: data role only |

## An I2C read is not passive
It writes the I2C controller, and the device address and the register address go out on the bus. These are **all** the writes, all in the I2C0 controller at 0x2_3501_0000 [verified: base: ioreg and reviewer, `t8103.dtsi`; offsets: reviewer, Linux `drivers/i2c/busses/i2c-pasemi-core.c`; bit positions: [hypothesis]; the tool refuses if the ADT `/arm-io/i2c0` reg[0] differs]:

| Register | When | Value |
|---|---|---|
| MTXFIFO +0x00 | each status read, four words in this order | START\|addr<<1 (0x170 / 0x17e); the register address; START\|addr<<1\|1 (0x171 / 0x17f); READ\|STOP\|(bytes+1) |
| SMSTA +0x14 (write 1 to clear) | before a read if XEN (bit 27) is set; at exit if XEN was clear when found | 0x0800_0000 |
| CTL +0x1c | **only after a NACK, bus error, time-out, short read or Ctrl-C inside a transaction** | value found \| MTR (bit 9) \| MRR (bit 10), then the value found |
| SMSTA +0x14 | only in the same recovery | the XEN and error bits that are set |

Reading MRXFIFO (+0x04) also removes a byte from the controller's FIFO.

Rules the tool keeps: it refuses unless every gate of `/arm-io/i2c0` and the `i2c0` domain read ACTIVE and the controller is idle and clean (XIP, JMD, JAM, MTO, MTA, MTN, TOM (bit 6), MRNE clear, MTE set); polling is bounded (200 reads and 0.25 s); no retry; after a failure it flushes once and stops (exit 3). Ctrl-C recovers in the same way and exits 3. Left as found: CTL; SMSTA except that a XEN bit found set stays set. After a time-out the state of the bus is not known.

## m1n1's own I2C class is not used
The task preferred the proxyclient's I2C API if it could be checked. No m1n1 checkout is on the build Mac, so what it writes could not be verified, and the closed list above could not be promised. [hypothesis, from memory] its constructor also enables the PMGR clocks (a PMGR write) and its read loop has no time-out.

## Forbidden (unchanged)
Any CD3217 register data write; any command register (CMD1 and the 4CC commands, including the power-state one); any PHY or pipehandler write; any PMGR write or other power change; reading an unpowered block; any other I2C device or register.

## Enforcement
One function, `Access.check`, is consulted for every proxy read and write; `tools/m3a/test_usbport.py` checks it with a fake proxy. The fake I2C controller has the same hypothesised layout as the tool: **only hardware can show that the layout is right.** A wrong layout under a right base could write an unintended bit of the I2C controller; the idle check is what stops it early.

## Not covered
These reads show the hardware as m1n1 left it (device mode), not what G2 sees. The PHY window for the guest (D-2) needs its own ADR.

## `ehw2.py`: PHY words only with `--phy`
`ehw2.py` expected ADT `atc-phy<N>` reg[0] = 0x3_8300_0000 (the Linux "core" block); ioreg says 0x3_82a9_0000 / 0x5_02a9_0000, so it never read the PHY. The address is now right, and the four words (+0x00, +0x04, +0x08, +0x1c, the ones m1n1 writes) are read **only with `--phy`, off by default**, and only with `atc<N>_common`, `_usb` and `_usb_aon` all ACTIVE. Without it the report says `PHY: not read (needs --phy and Marco's yes)`. The Monday runner does not pass it.
