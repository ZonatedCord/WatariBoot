<!-- SPDX-License-Identifier: MIT -->
# M1 internal keyboard: our sequence against Linux, U-Boot and OpenBSD

2026-12-27. Source reading only; nothing ran on the M1. Read by four agents, checked by a fifth that had not taken part. Facts only, no code copied.

Sources: AsahiLinux/linux `8488d50bbc52` (GPL), AsahiLinux/u-boot `b33034a515a0` (GPL), openbsd/src `dcde88372457` (ISC-style), AsahiLinux/m1n1 `1c6e5d891462` (GPL, register names only). Ours: `drivers/spi-hid/src/`, `WatariSpiKbdProbeCore.c`.

## Same in ours and Linux [verified: sources above]
Power domain `ps_spi3`; 120 MHz clock, 8 MHz bus, CLKDIV 15; enable pin 195 active high, pulse 1 / 5 ms / 0 / 5 ms / 1 / 50 ms; ready pin 13 on the nub controller, active low; software chip select with 65 / 65 / 250 us; 256-byte packets, CRC-16 seed 0; 200 us before the 4-byte status, chip select held; message header, reply flag and device-count offset.

## Differences that matter, most important first
| # | Ours | Others | Consequence | Change |
|---|---|---|---|---|
| 1 | SPI3 pins 46-49 are neither set nor read | function 1 in the device tree; Linux and OpenBSD apply it | if the boot chain did not set them, we read only zeros or ones [hypothesis] | read `pinctrl_ap` +0xb8, +0xbc, +0xc0, +0xc4 first (bits 6:5 = 1 expected); write only if wrong, with Marco's yes |
| 2 | the first packet must be the boot packet; anything else ends the session (`core_disc.c`, `boot_packet`) | Linux drops it and keeps waiting, up to 1 s | one stray or empty packet loses the keyboard | skip and keep waiting within the same 1 s |
| 3 | a timeout on interface info or on any descriptor is fatal | Linux ignores both and goes on | a trackpad problem loses the keyboard | only boot, device info and the keyboard descriptor stay mandatory |
| 4 | keys only after full discovery, no fallback (`spk_session`) | U-Boot sends nothing and reads keys | a protocol error looks like a dead bus | fallback: raw read, fixed 8-byte key report, log what arrives |
| 5 | a transfer ends on byte counts **and** both XFER flags | U-Boot and OpenBSD: byte counts only | if the flags do not latch with interrupts masked, every transfer times out [hypothesis] | end on byte counts; log the flags |
| 6 | 16 skipped packets allowed | no such limit | empty packets could use it up in about 10 ms [hypothesis] | bound by time, not by count |

Also: our comments say Linux's device limit is 3. It is 4, and fewer than 4 is rejected; our minimum of 3 is looser and harmless.

## State, 2026-12-27
| Row | State |
|---|---|
| 1 | read and judged by G1b and, before its first write, by G2: **written, host-tested, not run on the M1**. Writing the pins: not written, needs Marco's yes. The Windows driver reads them before its first write since 2026-12-28 (host-tested) |
| 2 | **written, host-tested, not run on the M1** |
| 3 | **written, host-tested, not run on the M1** |
| 4 | EDK2 probe only: **written, host-tested, not run on the M1** |
| 5 | **written, host-tested, not run on the M1** |
| 6 | **written, host-tested, not run on the M1** |

## Not settled
- **CLKDIV:** OpenBSD writes twice the value (30). Linux and U-Boot write 15, as we do. If OpenBSD's reading were right, our bus would run at 16 MHz. To check on the M1 by timing one transfer.
- Whether the keyboard sends keys with no command at all: U-Boot's code relies on it; not seen by us.
- How long the ready line stays low after a read; the real j293 descriptors against our parser.

## Target design: efficient and low power
Requested by Marco on 2026-12-27.
- **Windows, final:** interrupt on the ready pin; the driver reads one packet per event and does nothing while idle. This is how Linux and OpenBSD work. Our Windows driver polls on a timer today: test stage only.
- **Missing piece:** the nub GPIO interrupt (AIC 330 to 336) is not routed to the guest. The layer already has a device-interrupt path (`el2/vgic/pirq_aic.c`); whether it fits a level GPIO group shared with other pins needs a design. This is gate G5.
- **Firmware:** read the ready pin (one register) and fetch 256 bytes only when it is low. The raw read of row 4 is used only if the ready pin does not work.
- **Sleep:** enable pin low, full bring-up on wake. Linux powers the device off in suspend; it does not repeat discovery on resume.

## Order of work
1. Rows 2 to 6 in the shared library, with host tests for a stray first packet, a silent trackpad and unlatched flags. No hardware needed.
2. Pin-function read added to the read-only gate G1b.
3. First keys on the M1 with polling.
4. Interrupts, then sleep.

Steps 1 and 2 change the keyboard firmware, so the three keyboard bundles were rebuilt as `day7c-spikbd-*`; do not use the older ones.
