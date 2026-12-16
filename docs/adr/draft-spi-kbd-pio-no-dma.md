<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): The internal keyboard path uses programmed I/O only: no DMA, no SIO DART

- Date: 2026-12-14 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/watari-spi-kbd/`.
- **This ADR approves no hardware step.**

## Context
Our own notes disagree about DMA on the SPI path: `re/m3b-inherited-state.md:25` says "no DMA masters involved on SPI", while `:104` says the controller uses SIO DMA "only if configured", with the SIO DART at 0x235004000 [verified: both lines of that file; neither is measured]. The USB route needed a DART decision and a layer-wide exposure analysis (`docs/adr/draft-usb-bypass-isolation.md`). A keyboard moves very little data: input reports are small and arrive at human rates.

## Decision (proposed)
1. The driver moves every byte through the controller's FIFO by CPU reads and writes (**PIO**). `wsh_ctrl_init` writes the config word with a mode field that is not DMA and reads it back; a mismatch is `WSH_E_REGMAP` and nothing further is written (`v1` uses mode 1, "IRQ", with every interrupt enable at zero, as the Linux driver does for polled transfers: DESIGN-IN-THE-SMALL 2.1) [hypothesis H-1 on our machine].
2. The layer **never maps** the SIO DART, the SIO DMA engine or any `sio` register for this subsystem, in any mode; the SIO DART interrupt stays denied by default [verified: R: `el2/vgic/intr_map.c` default-deny rule].
3. Throughput check: a 256-byte packet at a bus rate of several MHz takes well under a millisecond, far below any polling period [hypothesis; arithmetic on H-3 and H-2; measured at G2].
4. If a measurement ever shows that PIO cannot work (for example the device or controller requires DMA), this ADR is reopened and a DART decision follows the watari-dart design (the dedicated driver route of `docs/design/watari-dart/`), as its own gate.

## Consequences
- No IOMMU question, no bypass, no isolation exposure: every access the driver makes is a CPU access covered by stage 2 (ARCHITECTURE 5.3).
- A little CPU time spent polling; irrelevant for a keyboard.
- The libraries need no buffer-address or cache-maintenance code.

## Alternatives
| Option | Why not |
|---|---|
| SIO DMA with the SIO DART in bypass | reopens the DART exposure for a device that needs none; adds a window and a gate |
| SIO DMA with translation | needs the dedicated DART driver, not built; far outside the size of the problem |
