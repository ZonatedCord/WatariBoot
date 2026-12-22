<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): read the USB port state (PHY, pipehandler, CD3217) from the host tool

**Status:** decided by Marco, 2026-12-22, in chat (D-1 of `docs/procedures/m3a-day7.md`): amend the rule and prepare the tool. **It is not a permission to run it on the M1**: each run needs Marco's own yes that day, plus the standing conditions of a hardware day.

## Context
F-56: at G2 the DWC3 in host mode shows no device on its root ports. Three causes cannot be told apart without the port's state: no 5 V, wrong data role, USB2 PHY still set up for device mode. Until now `docs/design/watari-usb/PRD.md` and `tools/m3a/README.md` excluded PHY power-up registers and any I2C access.

## Decision
`tools/m3a/usbport.py`, on the host, through the m1n1 proxy, before the jump, may:

**(a) Read** these MMIO words of one port (N = 0, 1; the N = 1 address is the N = 0 one + 0x1_8000_0000):

| Block | ATC0 address | Words |
|---|---|---|
| USB2 PHY | 0x3_82a9_0000 | +0x00 USBCTL, +0x04 CTL, +0x08 SIG (host signals), +0x1c MISCTUNE |
| Pipehandler | 0x3_82a8_4000 | +0x0c MUX_CTRL, +0x1c AON_GEN, +0x20 NONSELECTED_OVERRIDE |

Bases [verified: `re/m3b-usb-display-windows.md` 2.2]. PHY offsets [verified: `re/m3b-inherited-state.md` 4.2, the words m1n1 `usb_init` writes]; PHY register names [hypothesis]. Power first: every clock-gate of `atc-phy<N>` and `usb-drd<N>` and the domains `atc<N>_common`, `_usb`, `_usb_aon` read ACTIVE.

**(b) Read**, only with the explicit option `--cd3217`, these status registers of the CD3217 of the port (I2C0, address 0x38 or 0x3f [verified: `re/m3b-usb-display-windows.md` 2.3]; which port has which address is [hypothesis]):

| Register | Address | Bytes |
|---|---|---|
| MODE | 0x03 | 4 |
| SYSTEM_POWER_STATE | 0x20 | 1 |
| STATUS (plug, power role, data role, VBUS) | 0x1a | 8 |
| POWER_STATUS | 0x3f | 2 |
| DATA_STATUS | 0x5f | 4 |

The addresses, lengths and field meanings are **[hypothesis]** (TPS6598x host interface as the Linux `tipd` driver and TI's documents describe it, from memory, not re-read). The tool prints the raw bytes; the decode is a hint. A read is assumed to clear nothing in the chip [hypothesis].

## An I2C read is not passive
It writes the I2C controller, and the device address and the register address go out on the bus. These are **all** the writes, all in the I2C0 controller at 0x2_3501_0000 [hypothesis: base and layout as Linux `i2c-pasemi` drives the PASemi controller; the base must also equal the ADT `/arm-io/i2c0` reg[0] or the tool refuses]:

| Register | When | Value |
|---|---|---|
| MTXFIFO +0x00 | each status read, four words in this order | START\|addr<<1 (0x170 / 0x17e); the register address; START\|addr<<1\|1 (0x171 / 0x17f); READ\|STOP\|(bytes+1) |
| SMSTA +0x14 (write 1 to clear) | before a read if XEN (bit 27) is set; at exit if XEN was clear when found | 0x0800_0000 |
| CTL +0x1c | **only after a NACK, time-out, short read or Ctrl-C** | value found \| MTR (bit 9) \| MRR (bit 10), then the value found |
| SMSTA +0x14 | only in the same recovery | the XEN and error bits that are set |

Reading MRXFIFO (+0x04) also removes a byte from the controller's FIFO.

Rules the tool keeps: it refuses unless every gate of `/arm-io/i2c0` and the `i2c0` domain read ACTIVE and the controller is idle and clean (XIP, JMD, JAM, MTO, MTA, MTN, MRNE clear, MTE set); polling is bounded (200 reads and 0.25 s); no retry; after a failure it flushes once and stops (exit 3). Left as found: CTL; SMSTA except that a XEN bit found set stays set. After a time-out the state of the bus is not known.

## m1n1's own I2C class is not used
The task preferred the proxyclient's I2C API if it could be checked. No m1n1 checkout is on the build Mac, so what it writes could not be verified, and the closed list above could not be promised. [hypothesis, from memory] its constructor also enables the PMGR clocks (a PMGR write) and its read loop has no time-out.

## Forbidden (unchanged)
Any CD3217 register data write; any command register (CMD1 and the 4CC commands, including the power-state one); any PHY or pipehandler write; any PMGR write or other power change; reading an unpowered block; any other I2C device or register.

## Enforcement
One function, `Access.check`, is consulted for every proxy read and write; `tools/m3a/test_usbport.py` checks it with a fake proxy. The fake I2C controller has the same hypothesised layout as the tool: **only hardware can show that the layout is right.** A wrong layout under a right base could write an unintended bit of the I2C controller; the idle check is what stops it early.

## Not covered
These reads show the hardware as m1n1 left it (device mode), not what G2 sees. The PHY window for the guest (D-2) needs its own ADR.
