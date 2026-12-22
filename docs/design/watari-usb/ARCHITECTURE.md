<!-- SPDX-License-Identifier: MIT -->
# ARCHITECTURE: USB for Windows on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb` · Date: 2026-11-29 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Marking: **[verified: source]** or **[hypothesis]**. Sources: `R:` = file of this repo; `usb-route` = `re/usb-route.md`; `m3b-usb` = `re/m3b-usb-display-windows.md`; `EL2` = `docs/design/watari-el2/`; `DEVIRQ` = `docs/design/watari-el2-devirq/`; `M1BOOT` = `docs/design/watari-el2-m1boot/`.
- The architecture rule of the project: **only the minimal EL2 layer** (vGIC, PSCI, timer, IPI) sits under the guest; everything else is native in the guest [verified: R: `CLAUDE.md` "Allowed architecture"]. No USB code runs at EL2.

## 1. Where each piece lives (one-page answer)

| Piece | Lives in | Why there |
|---|---|---|
| Measurement of power, DART, DWC3 state (read-only, day G1) | host Mac, `tools/m3a/ehw3.py`, over the m1n1 proxy | Same mechanism as `ehw0`/`ehw2` (reads only); needs no new firmware; the per-block power gates from the ADT can be read first [verified: usb-route 6.1; R: `re/m3a-ehw0-measurements.md`] |
| MMIO windows of DWC3 and the two DARTs | layer stage 2, as **passthrough Device-nGnRnE mappings, not traps**; permissions chosen by mode | Trapping would put an EL2 emulator in the DMA control path and violate the "minimal" rule; stage-2 permissions enforce the gates in hardware (ADR bringup-location) |
| DART check and bypass write | EDK2 DXE driver `WatariDartDxe` | A handful of register writes (NTASP-style) [verified: usb-route 2.2]; stays out of the layer; the layer keeps the DART interrupt denied |
| DWC3 host bring-up (USB 2.0) | EDK2 DXE driver `WatariDwc3HostDxe` | About 200 lines in NTASP's precedent [verified: usb-route 1.3]; same code serves the EDK2 test and the Windows hand-over |
| EDK2 xHCI stack (keyboard, stick) | stock `XhciDxe`/`UsbBusDxe`/`UsbKbDxe` plus our read-only `WatariUsbRoReadDxe` (no Block I/O), **test build only** | Proving ground; production needs only the host bring-up, Windows has its own stack [hypothesis: Windows needs no EDK2 USB stack, it only needs the controller in host mode and halted] |
| xHCI node for Windows | ACPI SSDT installed by `WatariUsbSsdtDxe` only after the bring-up succeeded | A static DSDT node would show a dead controller to Windows when bring-up failed; the RAM-disk driver already installs an SSDT conditionally (precedent) [verified: R: `edk2-apple/WatariM1Pkg/README.md` T21] |
| `_CCA`, `_CID` | values in the SSDT template chosen by measurement (coherency probe, xECP walk) | A wrong `_CCA` corrupts silently (usb-route 4.5) |
| AIC 777 -> vSPI 809 | existing layer `intr_map` + `pirq_aic`; **no change** except the guard counters | Already allowed and tested [verified: R: `el2/vgic/intr_map.c`, DEVIRQ 228] |
| DART error interrupt 781 | stays denied in the layer; the DXE driver polls `ERROR` at checkpoints | A fault is a counted line, never a storm [verified: R: `el2/vgic/intr_map.c` comment; DEVIRQ 228] |
| Isolation of the layer's carve-out against bypass DMA | accepted and recorded; optional canary check in the layer (ADR bypass-isolation) | Bypass cannot exclude a range; translation (route (b)) is the only real mitigation |
| Route (b) (RAM below 4 GB + DART tables) | not built; interface slot and design only; would be a layer module `usb-dart-xlat` | Built only if a switch criterion fires (ADR dma-route) |
| Bench model of all the above | bench part 3 (`watari-dart`, `sysbus-xhci`, AIC 777/781) | Regression net, not an oracle (R: `draft-m1-bench-independence.md`) |

## 2. C4 views

### 2.1 Context
```mermaid
flowchart LR
  marco["Marco / Ciani"] -->|"gates G0-G5 (incl. G1b), hardware days"| sys
  subgraph sys["Watari Boot on the M1 (j293)"]
    usb["watari-usb"]
    layer["Watari EL2 (layer)"]
    edk2["EDK2 (WatariM1Pkg)"]
    win["Windows 11 ARM64 (inbox USBXHCI)"]
  end
  host["Host Mac: m1n1 proxy, ehw3.py"] -->|"read-only measurement"| hw["M1 hardware: PMGR, DART, DWC3, ATC PHY"]
  usb --> hw
  dev["USB keyboard, empty USB stick (plugged before boot)"] --> hw
  bench["QEMU M1-like bench (part 3)"] -.->|"regression net"| usb
  m1n1["m1n1 (loader, MIT 1.6.1)"] -->|"hand-over: PMGR on, DART bypass, DWC3 halted in device mode"| layer
```

### 2.2 Container (boot chain and who touches the USB hardware)
```mermaid
flowchart TB
  subgraph hostmac["Host Mac"]
    ehw3["ehw3.py (read-only reader)"]
    loader["watari-load.py (gate flags)"]
  end
  subgraph m1["Real M1"]
    m1n1c["m1n1: powers atc-phy, dart-usb, usb-drd; DWC3 left in device mode, halted"]
    subgraph el2["EL2: Watari EL2 layer"]
      uw["usb-windows: window table, stage-2 mapping by mode, guest FDT node"]
      intr["intr_map / pirq_aic: AIC 777 -> vSPI 809; 778-781, 736 denied"]
    end
    subgraph el1["EL1: EDK2 then Windows"]
      plat["WatariUsbPlatformLib: FDT node, MMIO ops"]
      dart["WatariDartDxe: verdict + bypass bits"]
      dwc3["WatariDwc3HostDxe: DWC3 to host, halted xHCI, ready protocol"]
      ssdt["WatariUsbSsdtDxe: xHCI SSDT"]
      stock["EDK2 USB stack (test build only)"]
      winusb["Windows USBXHCI"]
    end
  end
  ehw3 -->|"proxy reads"| m1n1c
  loader -->|"cmdline wel2.usb=..."| uw
  uw -->|"/watari-usb node"| plat
  plat --> dart
  plat --> dwc3
  dart -->|"route ready"| dwc3
  dwc3 -->|"ready protocol"| ssdt
  dwc3 --> stock
  ssdt -->|"ACPI"| winusb
  intr --> winusb
```

### 2.3 Component dependency graph (acyclic)
```mermaid
flowchart BT
  plat["WatariUsbPlatformLib"]
  dart["WatariDartDxe"] --> plat
  dwc3["WatariDwc3HostDxe"] --> plat
  dwc3 -->|"reads protocol"| dart
  ssdt["WatariUsbSsdtDxe"] -->|"reads protocol"| dwc3
  uw["usb-windows (layer)"]
  ehw3["ehw3 (host)"]
  uw -.->|"FDT node (data only)"| plat
  ehw3 -.->|"register-offset table (generated, data only)"| plat
```
No cycles: arrows point to what is depended on; the dotted edges are data contracts (a file format), not link-time dependencies. `WatariUsbSsdtDxe` depends on the *protocol GUID* of `WatariDwc3HostDxe`, not on its code.

## 3. Modules

| Module | Single responsibility | Public interface | Depends on |
|---|---|---|---|
| `ehw3` (`tools/m3a/ehw3.py`, host) | Read the USB-related state of the M1 over the m1n1 proxy without writing, each block's power gate (from the ADT) first | `ehw3.py --step M0..M8 [--ctl 0\|1]` prints one table; exit code 2 on an unpowered block | m1n1 proxyclient (existing `ehw2` helper module) |
| `usb-windows` (layer, `el2/boot/usb_windows.c`) | Map the fixed MMIO windows of the chosen mode into guest stage 2 and describe them in the guest FDT | `usb_windows_parse(cmdline) -> mode`, `usb_windows_map(s2, mode)`, `usb_windows_gfdt_fill(out, mode, ctl, powered_mask)` | `wel2-s2`, `wel2-fdt`, `plat_m1` table |
| `WatariUsbPlatformLib` (EDK2 library) | Read the `/watari-usb` node and give the DXE drivers an MMIO access table | `WatariUsbGetNode()`, `WATARI_MMIO_OPS` (read32/write32/delay), register-offset header, short panel strings | `FdtClientDxe` |
| `WatariDartDxe` | Decide the DART verdict for one controller and, only in mode `dma`, set bypass on its enabled streams | `WatariDartProbe()`, `WatariDartDecide()` (pure), `WatariDartApplyBypass()`, protocol `gWatariDmaRouteProtocolGuid` | `WatariUsbPlatformLib` |
| `WatariDwc3HostDxe` | Bring the DWC3 core to xHCI host mode (USB 2.0) and leave the xHCI halted | `WatariDwc3HostInit()`, `WatariDwc3Quiesce()`, protocol `gWatariUsbHostReadyProtocolGuid` | `WatariUsbPlatformLib`, `gWatariDmaRouteProtocolGuid` |
| `WatariUsbSsdtDxe` | Install the xHCI SSDT when the host-ready protocol reports success | none (an `EndOfDxe` callback) | `gWatariUsbHostReadyProtocolGuid`, `EFI_ACPI_TABLE_PROTOCOL` |

Single-responsibility check: each description above contains one task (the "and" in `usb-windows` joins two steps of one table, mapping and describing; if review objects, the FDT writer is a second function of the same file, not a second module).

Not modules (configuration and tooling): the test-build DSC flag `WATARI_M1_USB`; the build-check change in `tools/build-edk2-m1.sh` (check 2's forbidden list is an unanchored `Xhci|Usb` grep [verified: R: `tools/build-edk2-m1.sh:139-146`]: it must be anchored on the stock module names so that `WatariUsbPlatformLib` and `WatariUsbSsdtDxe` pass in production, and the flag lifts it for the stock stack only in the test build); the loader gate flags; the bench part 3 (its own subsystem, `docs/design/m1-like-bench/`).

## 4. The layer: what it must do and must not do

**Must do**
1. With `wel2.usb=off` (default): nothing; the FDT has no `/watari-usb` node; no mapping changes. A bench regression proves byte-equal stage-2 tables against today's.
2. With another mode: map the windows of the table below at 16 KB granule, Device-nGnRnE, with the stage-2 access permission of the mode (S2AP read-only in `probe`, read-write where a gate allows writes). Every base and length is 16 KB aligned; the code asserts it [verified: both DARTs are 0x4000 long and the DWC3 base is 0x4000-aligned, usb-route 1.2].
3. Describe the same windows, the interrupt (`watari,gsiv` = 809) and the mode in the guest FDT node (a `usb` member of `struct wel2_gfdt_in`), generated from the same table row as the stage-2 mapping (one source of truth, as for the vSPI number, DEVIRQ N3).
4. Keep AIC 777 allowed (level, vSPI 809, masked from ack to EOI). AIC 778-780 and 736 are in the denied list `t8103_denied[]`; AIC 781 is in no table and is denied by default and masked at the AIC at init [verified: R: `el2/vgic/intr_map.c`, `el2/vgic/pirq_aic.c`, per the review; DEVIRQ 228]. A denied line that fires never reaches the guest.
5. The modes are selected by `wel2.usb=` and need the deliberate tokens `wel2.usb.gate=G2|G3` (for `host|dma`) and `wel2.usb.powered=<mask>` (set by the loader after its power check); a missing token is fatal at boot.
6. A guest write that a mode does not allow is a stage-2 permission fault, which is a **halt with a panel dump** in the layer [verified: per the review, R: `el2/boot/main.c:670-690`, fatal at `:134-156`], not a log line.
7. Log one line per mapped window at boot (`USB win <name> <pa> <len> <perm>`), so the photo of the panel shows what the guest could touch.

**Must not do**
1. Not trap or emulate any DWC3, DART, PHY or xHCI register (no EL2 emulator in the DMA control path).
2. Not touch PMGR, I2C, the PD controller or the ATC PHY, ever.
3. Not enable the DART interrupt, and not program the DART (route (a) lets the guest do it; route (b) is a future layer module, not part of this design's implementation).
4. Not map any window in mode `off`, and not map the Apple vendor block at +0xcd00 in the **Windows** configuration (section 5.3).
5. Not make the guest RAM map non-identity for USB (route (b) would; that is why it is a fallback).

| Window (ATC0) | PA | Mapped length | Mode `probe` | `host` | `dma` | Note |
|---|---|---|---|---|---|---|
| DWC3 core + xHCI + global registers | 0x3_8228_0000 | 0x1_0000 (4 granules; the ADT length 0xcd00 plus the vendor block 0x3200 end inside the 4th) | RO | RW | RW | xHCI part is the first 0x8000; globals from 0xc100 (GCTL 0xc110) [verified: m3b-usb 2.4, 6] |
| DART stream 0 | 0x3_82f0_0000 | 0x4000 | RO | RO | RW | `STREAMS_ENABLE`, `TCR`, `CONFIG` at the offsets of usb-route 2.1 |
| DART stream 1 | 0x3_82f8_0000 | 0x4000 | RO | RO | RW | the second stream of the same controller |
| tier 2 (only after a G2 result says it is needed): `usb2phy`, pipehandler | 0x3_82a9_0000 / 0x3_82a8_4000 | one granule each [hypothesis: sizes from the ADT] | not mapped | RW (per-window ADR) | RW | Q-2; neighbouring registers in the same 16 KB granule are exposed [hypothesis, risk R-9] |

ATC1 (the second controller) is the same table with the +0x1_8000_0000 twins (0x3_8228_0000 -> 0x5_0228_0000; the table keeps absolute addresses as data, no offset arithmetic) (`0x5_0228_0000`, `0x5_02f0_0000`, `0x5_02f8_0000`) [verified: usb-route 1.2]; one row set per controller, selected by `wel2.usb.ctl=0|1`.

### 4.1 Layer canary (task U-22, optional, off by default)

Built from G2-6; `wel2.canary=1` turns it on, `0` or nothing leaves it off (any other value is a fatal boot-argument error). It is detection only: it
does not prevent a stray DMA write into the layer and it never halts the layer.

- **What is checked:** CRC-32 of the layer's `.text` (`__image_start` .. `__text_end`), of `.rela.dyn` + `.rodata` + `.data.rel.ro` (`__text_end` ..
  `__rodata_end`) and of the used part of the stage-2 table pool (the root table and every table below it, 19 x 16 KB on the QEMU bench). Not `.data`,
  `.bss`, stacks: they change by design. The CRC is taken once at boot (after `stage2_init`, after the relocation loop), then re-checked incrementally.
- **Stage 2 is static after boot** [verified: el2/boot/main.c `stage2_init()` is the only place that builds or edits the stage-2 tables, run once before
  the first eret; el2/vgic/pt.c `wel2_vtcr` leaves VTCR_EL2.HA/HD = 0, so the hardware walker never writes an access/dirty flag; `fb_handover` in stage1.c
  does not touch stage 2], so no region needs excluding.
- **Cost:** a slice is at most 64 KB of table-driven CRC (about 4 cycles per byte [hypothesis], roughly 0.1 ms on an M1 core), one slice per second,
  taken at the end of an EL2 exit by one core at a time (try-lock, no lock held, same pattern as the framebuffer shadow); with the QEMU image
  (192 KB text, 32 KB rodata, 304 KB tables) a full pass is 9 slices, so a change is seen within about 9 to 18 s. Off, the cost is one flag test per exit.
  The layer measures the boot pass and the worst slice with CNTPCT and prints them (`canary: boot pass took ticks`, `canary: worst slice so far`).
- **On a mismatch:** the console prints `LAYER CRC BAD <regions>` and the panel's last-error line shows the same (red, sticky; names TEXT, RODATA, S2).
- **Bench test hook (not in normal builds):** build with `XFLAGS=-DWEL2_CANARY_TEST=1` and boot with `wel2.canary=1 wel2.canary.test=flip`: 3 s after boot a
  test-only 16-byte const object in `.rodata` is changed by one bit. rodata is RO at EL2 stage 1, so that build maps `[__text_end, __rodata_end)` RW
  (stage1.c, `layout.ro_hi = text_hi`); the object, the hook and the RW mapping do not exist in a normal build (nm shows no `canary_test_flip_hook` or
  `g_can_victim`, and `wel2.canary.test=` is a fatal error there).

## 5. Data flows

### 5.1 Staged flow (what happens, in which gate)
```mermaid
sequenceDiagram
  participant H as Host (ehw3, loader)
  participant M as m1n1
  participant L as Layer (usb-windows)
  participant E as EDK2 DXE (test build)
  participant W as Windows
  Note over H,M: G1 read-only day: nothing but reads
  H->>M: proxy reads: the per-block power gates from the ADT first, then DART, DWC3, xHCI, ADT
  M-->>H: values (or abort on unpowered block)
  Note over H,W: G1b mode probe: all windows read-only, verdict after the hand-over
  Note over H,W: G2 mode host: DWC3 writes, Run/Stop stays 0, no xHCI registered
  H->>L: wel2.usb=host --gate G2
  L->>E: FDT node, windows mapped (DART RO)
  E->>E: DART verdict (read), DWC3 host init, xHCI halted, print PORTSC
  Note over H,W: G3 mode dma: bypass + running xHCI
  H->>L: wel2.usb=dma --gate G3
  E->>E: set bypass bits (unlocked only) or find them set, register xHCI, start it, keyboard, stick
  Note over H,W: G4 Windows
  E->>E: quiesce xHCI at ExitBootServices
  E->>W: SSDT xHCI node (ready protocol OK)
  W->>W: USBXHCI starts; level IRQ 777 -> vSPI 809 through the layer
```

### 5.2 DMA data flow and where it escapes the layer
```mermaid
flowchart LR
  drv["Guest xHCI driver (EDK2 or Windows)"] -->|"TRBs, buffers in guest RAM (IPA = PA >= 0x8_0000_0000)"| ram["RAM"]
  ctl["DWC3 xHCI master (AXI)"] -->|"stream 0 / 1"| dart["DART x2 (bypass TCR bits)"]
  dart -->|"36-bit output, no CPU stage 2 in this path"| ram
  s2["Layer stage 2 (CPU only)"] -.->|"does not apply to DMA"| ram
  layer["Layer carve-out (32 MB, not in guest map)"] --- ram
```
The CPU's stage 2 does not apply to the DART path [verified: m3b-usb 3 and usb-route 3.4]. Bypass therefore reaches every RAM address the controller is asked to use, including the carve-out; the exposure is analysed in ADR bypass-isolation.

### 5.3 What Windows sees versus what EDK2 sees
- **EDK2 stage (test build, mode host or dma):** the four DWC3 granules, the DART granules. EDK2 needs the global registers (GCTL at 0xc110) to switch the core to host mode.
- **Windows stage:** the xHCI is described by the SSDT with a `_CRS` of 0x8000 bytes only, so Windows never addresses the globals or the Apple vendor block. In the G4 configuration the DXE calls the release hypercall `WEL2_USB_RELEASE` once at ExitBootServices (the layer only narrows): the DWC3 mapping shrinks to 0x8000 and the two DART windows are unmapped, because Windows never needs the DART or the DWC3 globals. Not needed for G2/G3. If Marco declines the extra layer code, the stage-2 mapping stays at four granules plus the DART windows and only the `_CRS` keeps Windows away [hypothesis].

## 6. Boundaries and contracts between modules

| Boundary | Contract | Failure mode (and what the consumer does) |
|---|---|---|
| layer -> EDK2: `/watari-usb@<base>` (built by `guest_fdt_build` from a `usb` member of `struct wel2_gfdt_in`; size 0 = byte-identical blob) | Properties: `compatible = "watari,usb-host"`, `reg` (list of absolute window base+length), `watari,mode` (`probe`/`host`/`dma`), `watari,ctl` (0/1), `watari,gsiv` = <809> (a private property, not `interrupts`, which would need an interrupt-parent here), `watari,powered` (mask of blocks the loader found powered), `watari,dma-type` (`coherent`/`noncoherent`), `watari,route` (`bypass`/`layer`). No node means USB off | a missing or malformed node: every DXE driver returns `EFI_NOT_FOUND`, prints `USB: no node`, the boot continues unchanged |
| `WatariDartDxe` -> `WatariDwc3HostDxe`: `gWatariDmaRouteProtocolGuid` | `{ Route, Verdict, StreamMask, Status }` published once, after the DART step; absent in mode `probe`/`host` | no protocol: `WatariDwc3HostInit` in mode `host` still runs (no DMA needed); in mode `dma` it refuses (`EFI_NOT_READY`) |
| `WatariDwc3HostDxe` -> `WatariUsbSsdtDxe`: `gWatariUsbHostReadyProtocolGuid` | `{ Status, HcivVersion, Ac64, Cca, DebugCap, PortCount }`; published only after the xHCI reads back halted with `CNR = 0` | `Status != EFI_SUCCESS` or no protocol: no SSDT; Windows sees no USB (the situation of today) |
| ACPI -> Windows | `_HID`, `_CID`, `_UID`, `_CRS`, `_CCA`, root hub child (ADR acpi-xhci-node) | Windows shows the device with a problem code; the bench N2 test expects code 10 on an unbacked address |
| `ehw3` -> docs | one table of values with the register name, the offset, the value, a `[HW]` tag | an unpowered block: the tool stops before the read and prints the PMGR word |

## 7. Extension points (explicit)

| To add | How | Existing modules edited? |
|---|---|---|
| The second controller (ATC1) | one more row set in the layer table and one more FDT node (`watari,ctl = 1`); a second SSDT instance with `_UID` 1 | no (rows are data) |
| DART translation (route (b)) | the layer module `usb-dart-xlat` sets `watari,route = "layer"`; `WatariDartDxe` then reports `ROUTE_OWNED_BY_LAYER` and writes nothing | `WatariDartDxe` already has the branch (designed in now, so no later edit) |
| USB 3 | a new module `WatariAtcPhyDxe` (ADT tunables, orientation) between `WatariDartDxe` and `WatariDwc3HostDxe`, published as another protocol; the DWC3 driver reads it if present | no: optional protocol |
| PD controller / hot-plug | a new module `WatariTipdDxe` over a new I2C window row | no |
| A different SoC (t6000, t8112) | new window rows and new ADT-derived numbers; the DART variant (`apple,t8103-usb4-dart` has no bypass [verified: usb-route 2.1]) selected by a verdict, not by `#ifdef` | rows only |
| A second ACPI device (a USB hub, `_UPC/_PLD`) | extra ASL in the SSDT template; `_CRS` unchanged | no |

## 8. Hand-over to Windows (state diagram)
```mermaid
stateDiagram-v2
  [*] --> Off: wel2.usb=off (default)
  Off --> Probed: mode probe (reads only)
  Probed --> HostInit: G2 gate, DWC3 init
  HostInit --> Halted: xHCI HCH=1, CNR=0
  Halted --> Ready: ready protocol success
  Halted --> Failed: any init error (printed, no SSDT)
  Ready --> Running: G3 gate, bypass + EDK2 stack (test build)
  Running --> Halted: ExitBootServices quiesce
  Ready --> WindowsOwns: SSDT installed
  Halted --> WindowsOwns: SSDT installed
```
The xHCI that EDK2 used must be halted and quiet at ExitBootServices because Microsoft requires interrupts of OS-managed devices to be masked there [verified: m3b-usb section 4, citing the Microsoft UEFI page]. `XhciDxe` is believed to halt and reset the controller in an ExitBootServices handler [hypothesis: from memory of the source; read it at implementation]; `WatariDwc3HostDxe` therefore also registers its own `WatariDwc3Quiesce` on the same event as defence in depth.
