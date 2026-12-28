<!-- SPDX-License-Identifier: MIT -->
# Internal keyboard and USB-C port: measurements on the j293

Sources: **D8** = M1 run of 2026-12-27, `day7c-spikbd-g1b-words`, read from Marco's photos; **D6** = M1 day 6 (`docs/sessions/2026-12-22-marco-01.md`); **MAC** = the macOS device registry of the same Mac (`ioreg`, read only, 2026-12-22 afternoon, macOS 26.5.1, model `MacBookPro17,1`). Identifiers and the calibration property are left out on purpose.

## Keyboard
| Item | Value | Source |
|---|---|---|
| SPI3 registers | `0x23510c000`, size `0x4000`, IRQ 617 | D6, MAC [verified] |
| Power gate | id 52, on at hand-over | D6 [verified] |
| **Reference clock** | **120 MHz**: `clock-ids` = 379, entry 379 - 256 = 123 of `arm-io` `clock-frequencies` | MAC [verified: table value] |
| Rule "id - 256" | gives 24 MHz for `uart0` and `uart2` (id 335), the known UART clock | MAC [verified: consistent on two nodes] |
| **Bus clock** | the `ipd` node's `reg` holds 125 and 20000. Read as nanoseconds: 125 ns = **8 MHz**, and 20 us of chip-select delay, which is what Asahi's comment says Apple's ADT contains | MAC [verified: numbers; hypothesis: meaning] |
| Enable | pin 195, AP controller, register `0x30C` = `0x00076A02`, level 0 at hand-over | D6 [verified] |
| Ready | pin 13, nub controller, register `0x034` = `0x00076A01`, level 1 | D6 [verified] |
| Chip select | pin 49 of the AP controller | D6, MAC [verified: ADT property] |
| Reset sequence property | names `function-spi_en`, then bytes `1e 00 00 01` | MAC [verified: bytes; hypothesis: a 30 ms wait] |

The G2 test firmware uses 120 MHz and 8 MHz, so these values agree with it. The clock divider register reads 2 at hand-over (D8, below): it neither confirms nor denies 8 MHz.

Our reset pulse holds enable low for 5 ms (`drivers/spi-hid/src/core_tables.c`). The `1e` above could be a 30 ms wait [hypothesis]. The 5 ms come from the Asahi driver, so no change is planned; if K-G2 gets no answer, this is the first timing to try on another day.

## The 13 words and the pin functions (D8, reads only, `writes=0`)
Names from Linux `drivers/spi/spi-apple.c` at `8488d50bbc52`. "Fits" means the value decodes to a sensible idle state under our table; a read cannot prove what a write does.

| Offset | Value | Decoded | Fits |
|---|---|---|---|
| 0x000 CTRL | 0 | not running | yes |
| 0x004 CFG | 0 | mode 0 (polled), 8-bit words | yes |
| 0x00c PIN | 3 | chip select high (released), keep MOSI | yes |
| 0x030 CLKDIV | 2 | value left by the firmware, not 15 | no information on 8 MHz |
| 0x10c FIFOSTAT | 0x00100000 | RXEMPTY, both levels 0 | yes |
| 0x130, 0x134, 0x138 | 0 | no interrupt enabled, no transfer flag | yes |
| 0x13c IF_FIFO | 0x20 | TXTHRESH: TX FIFO is empty | yes |
| 0x150 SHIFTCFG | 0x00080C07 | TX and RX on, 8 bits, CS override off | yes: already what our init sets |
| 0x154 PINCFG | 0x207 | keep CLK, CS, MOSI; CS idles high | yes; our init clears bit 9 as Linux does |
| 0x160, 0x168 | 0 | no delays | yes |

Pins 46-49 (`0x0B8`-`0x0C4`): 0x00874220, 0x00874220, 0x008742A0, 0x00874221: bits 6:5 = 1 on all four, so SPI3 is already routed. Enable (195) level 0 and ready (13) level 1, same registers as D6.

Clock: 120 MHz stays verified by the MAC row. The divider 15 is written by us; it is the value Linux computes for the same clocks. OpenBSD writes 30, twice as much. If it is aiming at the same 8 MHz, the unit divides by half the written value and our 15 gives **16 MHz**, faster than asked **[hypothesis: the OpenBSD formula was not checked against the hardware]**. The G2 run worked at whatever the rate is; timing one transfer on the M1 would settle it.

## USB-C port with the hub, in macOS
The hub was connected with the external disk, a USB stick and a mouse receiver, and no charger.
- The hub is on USB-C port 2, power controller `0x3f`, USB controller 1: the controller used for G2 [verified].
- It works as host at 480 Mb/s and 5 Gb/s with no charger, so in macOS **the Mac supplies the 5 V** on this port [verified].
- USB controller 1: root port 1 is USB2, root port 2 is USB3 [verified: `usb-port-number`]. In the G2 photos, `PORT0` (`PORTSC=000002A0`) is therefore the USB2 port and `PORT1` (`00000280`) the USB3 one.
- The power controller reported mode `APP` at boot, so it runs its own firmware [verified: bytes `04 41 50 50`]. [hypothesis] It can switch on the 5 V without the operating system.
- Same connection as on day 6 [Marco, in chat, 2026-12-22]: hub and mouse receiver work here under macOS.
