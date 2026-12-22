<!-- SPDX-License-Identifier: MIT -->
# ARCHITECTURE: internal keyboard in Windows Setup on the M1 (watari-spi-kbd)

- Project: Watari Boot, subsystem `watari-spi-kbd` · Date: 2026-12-14 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Marking and short sources as in the [PRD](PRD.md) header. `USB` = `docs/design/watari-usb/ARCHITECTURE.md` (the pattern reused), `DEVIRQ` = `docs/design/watari-el2-devirq/`.
- Project rule: **only the minimal EL2 layer** (vGIC, PSCI, timer, IPI) sits under the guest; everything else is native in the guest [verified: R: `CLAUDE.md` "Allowed architecture"]. No keyboard code runs at EL2.

## 1. Where each piece lives (one-page answer)

| Piece | Lives in | Why there |
|---|---|---|
| Measurement of ADT nodes and power state (G1) | host Mac, `tools/m3a/ehw4.py` over the m1n1 proxy | Same mechanism as `ehw0/ehw2/ehw3`; reads only; the ADT is already in the host's RAM copy [verified: R: `re/m3b-inherited-state.md` 5.5] |
| MMIO windows of SPI3 and the two pin controllers | layer stage 2, **passthrough Device-nGnRnE mappings, not traps**; permission by mode | Trapping would put an EL2 emulator in the driver's I/O path; stage-2 permissions enforce the gates in hardware (same decision as USB ADR bringup-location) |
| Interrupt lines (SPI3 completion, pin-controller group of the ready pin) | existing `intr_map` + `pirq_aic`, two data rows added only after their line numbers are `[HW]` and their trigger is known or accepted (Q-12) | The SPI3 line is a plain wired SPI like ANS/DWC3. The AIC path is wired into the M1 boot path since T6d but **not yet exercised on hardware for a device IRQ** [verified: R: `docs/design/watari-el2-devirq/DESIGN-STATUS.md:56` and its update paragraph; `re/m3a-ehw0-measurements.md` for the measured lines]; hence polling mode first. The pin-controller group line has **no `intr_map` precedent** (no GPIO-bank interrupt is in either table) [hypothesis: it is one AIC line per pin group, whose number and trigger G1/G5 must measure] |
| SPI HID protocol, controller PIO engine, pin access | three portable C11 libraries `spihid-core`, `spihid-ctrl`, `spihid-pin` (in `drivers/spi-hid/`) | One tested implementation for the Windows driver, the EDK2 test driver and the bench's host tests |
| Windows driver | `WatariSpiHid.sys`: KMDF **HID source driver on VHF**, bound to our own ACPI `_HID` | Public Microsoft model with no HID transport minidriver to write [verified: MS-VHF]; ADR spi-kbd-driver-model |
| ACPI node | SSDT installed by `WatariSpiKbdSsdtDxe` only when the FDT node says a mode other than `off` | A static DSDT node would show a dead device when the mode is off; the USB SSDT is the precedent [verified: R: `tools/check-dsdt-usb.py`, USB ARCHITECTURE section 1] |
| Proving ground | EDK2 test-build driver `WatariSpiKbdProbeDxe`: reset, discovery, key echo on the panel | Fast iteration without Windows; the same code becomes the optional ConIn driver (ADR spi-kbd-edk2-conin) |
| Setup injection | our own RAM-disk image: driver folder + answer-file fragment (`tools/spi-kbd/make-setup-media.sh`) | `boot.wim` stays untouched (no Microsoft binary edited by us); the BCD, however, needs a modified copy for `testsigning` (Q-8, deviation from the winram design's unchanged BCD); DISM into `boot.wim` is the fallback [verified: MS-DISM] |
| Power of `sio`, `sio_cpu`, `spi_p`, `spi3` | whoever left them on (iBoot, m1n1); **nobody in our stack touches PMGR** | The layer never touches PMGR (project decision); if G1 finds them off, the decision is Marco's (Q-4) |
| DMA | none; the SIO DART and the SIO DMA engine are never mapped | ADR spi-kbd-pio-no-dma |
| Bench model | bench part 4: `watari-spi3` sysbus device at the real address, a fake HID keyboard device, pin lines, AIC 617 | Regression net, not an oracle (R: `docs/adr/draft-m1-bench-independence.md`) |

## 2. C4 views

### 2.1 Context
```mermaid
flowchart LR
  marco["Marco / Ciani"] -->|"gates G0-G7, hardware days"| sys
  subgraph sys["Watari Boot on the M1 (j293)"]
    spi["watari-spi-kbd"]
    layer["Watari EL2 (layer)"]
    edk2["EDK2 (WatariM1Pkg)"]
    win["Windows 11 ARM64 (Setup/WinPE, then installed)"]
  end
  host["Host Mac: m1n1 proxy, ehw4.py"] -->|"read-only measurement"| hw["M1 hardware: PMGR, SPI3, pin controllers, ADT in RAM"]
  spi --> hw
  kbd["Internal keyboard + trackpad (SPI HID device, no coprocessor)"] --- hw
  bench["QEMU M1-like bench (part 4)"] -.->|"regression net"| spi
  m1n1["m1n1 (loader, MIT 1.6.1)"] -->|"hand-over: domains on as iBoot left them"| layer
```

### 2.2 Container (who touches the keyboard hardware)
```mermaid
flowchart TB
  subgraph hostmac["Host Mac"]
    ehw4["ehw4.py (read-only reader)"]
    loader["watari-load.py (gate flags, power check)"]
    media["make-setup-media.sh (driver folder + unattend fragment)"]
  end
  subgraph m1["Real M1"]
    ipl["iBoot/m1n1: SPI3 domains on, device state unknown"]
    subgraph el2["EL2: Watari EL2 layer"]
      sw["spi-windows: window table by mode, FDT node"]
      intr["intr_map / pirq_aic: AIC 617 and group line -> vSPI (mode irq only)"]
    end
    subgraph el1["EL1: EDK2 then Windows"]
      plat["WatariSpiKbdPlatformLib: FDT node, MMIO ops"]
      probe["WatariSpiKbdProbeDxe (test build): reset, discovery, key echo"]
      ssdt["WatariSpiKbdSsdtDxe: SSDT device"]
      subgraph libs["portable libraries (drivers/spi-hid/)"]
        core["spihid-core"]
        ctrl["spihid-ctrl"]
        pin["spihid-pin"]
      end
      drv["WatariSpiHid.sys (KMDF + VHF source driver)"]
      hid["Windows HID stack: vhf.sys, hidclass, kbdhid"]
    end
  end
  ehw4 -->|"proxy reads"| ipl
  loader -->|"cmdline wel2.spi=..."| sw
  sw -->|"/watari-spi-kbd node"| plat
  plat --> probe
  plat --> ssdt
  probe --> core & ctrl & pin
  drv --> core & ctrl & pin
  ssdt -->|"ACPI"| drv
  drv -->|"VhfReadReportSubmit"| hid
  intr --> drv
  media -->|"driver folder on the RAM-disk image"| drv
```

### 2.3 Component dependency graph (acyclic)
```mermaid
flowchart BT
  core["spihid-core (protocol, discovery state machine)"]
  ctrl["spihid-ctrl (controller PIO)"]
  pin["spihid-pin (enable and ready pins)"]
  plat["WatariSpiKbdPlatformLib"]
  probe["WatariSpiKbdProbeDxe"] --> core
  probe --> ctrl
  probe --> pin
  probe --> plat
  drv["WatariSpiHid.sys"] --> core
  drv --> ctrl
  drv --> pin
  ssdt["WatariSpiKbdSsdtDxe"] -.->|"FDT node (data only)"| plat
  sw["spi-windows (layer)"] -.->|"FDT node (data only)"| plat
  sw -.->|"FDT node / ACPI resources (data only)"| drv
  ehw4["ehw4 (host)"] -.->|"register-offset table, generated (data only)"| sw
```
`spihid-core`, `spihid-ctrl` and `spihid-pin` depend on nothing but a C11 freestanding compiler: they get all I/O through a callback struct (`wsh_io`). They do not depend on each other: the caller (driver) wires a transfer function from `spihid-ctrl` into `spihid-core` through a callback. Dotted edges are data contracts, not link-time dependencies. No cycles.

## 3. Modules

| Module | Single responsibility | Public interface | Depends on |
|---|---|---|---|
| `ehw4` (`tools/m3a/ehw4.py`, host) | Read the ADT nodes and the PMGR power state relevant to the internal keyboard over the m1n1 proxy, without writing | `ehw4.py --step A0..A5`; one table; exit code 2 on an unpowered block | m1n1 proxyclient (the existing `ehw2` helper module) |
| `spi-windows` (layer, `el2/boot/spi_windows.c`) | Map the fixed windows of the chosen mode into guest stage 2 and describe them in the guest FDT | `spi_windows_parse(cmdline, cfg) -> err`, `spi_windows_map(pt, cfg)`, `spi_windows_gfdt_fill(out, cfg)` | `wel2-s2` (`wel2_s2_map_dev_ro/rw`), `wel2-fdt` |
| `spihid-core` | Encode, decode and check SPI HID packets and messages, and run the discovery handshake as a state machine that returns actions | `wsh_pkt_*`, `wsh_msg_*`, `wsh_disc_*`, `wsh_hid_desc_check` | none |
| `spihid-ctrl` | Move bytes through the SPI controller by programmed I/O | `wsh_ctrl_init`, `wsh_ctrl_cs`, `wsh_ctrl_xfer` | none (callbacks `wsh_io`) |
| `spihid-pin` | Set the enable pin, read the ready pin, mask or acknowledge its interrupt | `wsh_pin_out`, `wsh_pin_in`, `wsh_pin_irq_*` | none (callbacks `wsh_io`) |
| `WatariSpiKbdPlatformLib` (EDK2) | Read the `/watari-spi-kbd` node and give the DXE drivers an MMIO table | `WatariSpiKbdGetNode()`, `WATARI_MMIO_OPS` | `FdtClientDxe` |
| `WatariSpiKbdProbeDxe` (EDK2, test build) | Run reset, discovery and key echo against the real device and print each step | none (a driver entry) | libs, `WatariSpiKbdPlatformLib` |
| `WatariSpiKbdSsdtDxe` (EDK2) | Install the SSDT when the node says a mode other than `off` | none (an `EndOfDxe` callback) | `WatariSpiKbdPlatformLib` (node only), `EFI_ACPI_TABLE_PROTOCOL` |
| `WatariSpiHid.sys` (Windows KMDF) | Own the device in Windows: bring it up at D0 entry, turn polls or interrupts into VHF input reports | PnP/power callbacks, VHF callbacks | libs, `vhf.sys` (inbox) |
| `setup-media` (host tool) | Place the driver package and the answer-file fragment on our RAM-disk image | `make-setup-media.sh <image> <driver-dir>` | `tools/m3a/build-winram-image.sh` output |

Single-responsibility check: every row above states one task; the "and" in `spi-windows` joins the two outputs of one table row (mapping and FDT), same as `usb-windows`.
Not modules (configuration and tooling): the loader gate flags (`--gate G2`, `--gate G5`) and power check; the EDK2 test-build flag `WATARI_M1_SPIKBD`; the data rows added to `intr_map`; the bench part.

## 4. The layer: what it must and must not do

**Must do**
1. `wel2.spi=off` (default): no mapping, no FDT node, tables byte-equal to today's (bench check S1).
2. Other modes: map the windows below at 16 KB granule, Device-nGnRnE, with the S2AP of the mode. Every base and length is 16 KB aligned; the code asserts it. SPI3 0x23510c000 and pinctrl_ap 0x23c100000 are 0x4000-aligned [verified: arithmetic on the addresses of `re/m3b-inherited-state.md` 5.4]; the nub pin controller is 0x23d1f0000, length 0x4000, also 0x4000-aligned [verified: Linux arch/arm64/boot/dts/apple/t8103.dtsi, pinctrl_nub reg; facts only; its interrupts AIC 330..336 are not routed by this build]; G1 confirms it against the ADT.
3. Describe the same windows, the interrupt numbers, the mode, the pin numbers and the keyboard layout code (copied from the ADT by the loader into a boot-argument token, because the layer has no ADT) in the guest FDT node, from the same table row as the mapping (one source of truth).
4. Keep every line other than the two listed below denied (default). In mode `irq` only: AIC 617 and the pin-controller group line of the ready pin (hwirq from G1) are allowed with the trigger **measured at G5 or accepted by Marco as level** (Q-12; G1 gives only the line numbers); vINTID is `32 + hwirq` because both are below the MSI pool 704-735 [verified: R: `el2/vgic/intr_map.c` 11-24 allow rows, 100-104 vINTID rule, and `el2/include/wel2_intr_map.h:29`; today 617 is in neither table, so it is default-denied].
5. Modes need the deliberate tokens `wel2.spi.gate=G1b` (for `probe`), `G2` (for `poll`) or `G5` (for `irq`) and `wel2.spi.powered=<mask>` set by the loader after its power check; a missing token is fatal at boot (same as USB FR-13/FR-15).
6. A guest write that a mode does not allow is a stage-2 permission fault = a **halt with a panel dump** [verified: R: `docs/design/watari-usb/ARCHITECTURE.md` 4 item 6].
7. Log one line per mapped window at boot (`SPI win <name> <pa> <len> <perm>`).

**Must not do**
1. Not trap or emulate any SPI3 or pin register.
2. Not touch PMGR, the SIO block, the SIO DART or any DMA engine, ever; not map any of them in any mode.
3. Not enable or program the SIO DART interrupt; not allow any line other than the two named.
4. Not map the Touch Bar controller `spi0` or the keyboard backlight PWM.
5. Not make any guest-visible change in mode `off`.

**Permissions follow the role assignment measured at G1, as data:** the rows below show the assignment of the Asahi DT (enable pin on `pinctrl_ap`, ready pin on `pinctrl_nub`). The layer's table gives each controller window a role field (`writes-in-poll` yes/no, `writes-in-irq` yes/no) filled from G1; if G1 shows the roles swapped (H-5), only these rows change, before G2. The window holding the enable pin is RW from `poll`; the one holding the ready pin is RO in `poll` and RW in `irq`.

| Window | PA | Mapped length | `probe` | `poll` | `irq` | Note |
|---|---|---|---|---|---|---|
| `spi3` controller | 0x2_3510_c000 [verified: inh 5.4] | 0x4000 [hypothesis: ADT length, G1] | RO | RW | RW | the whole controller block; side effects of reads (FIFO pop, H-11) are why `probe` uses a word whitelist in the guest (DESIGN-IN-THE-SMALL 5) |
| `pinctrl_ap` | 0x2_3c10_0000 [verified: inh 5.4] | 0x4000 [hypothesis: ADT length, G1] | RO | RW | RW | the enable pin (enable role: pin 195 per the Asahi DT [verified: inh 4.1] vs H-5); the 16 KB granule exposes **every** AP pin (R-6) |
| `pinctrl_nub` | 0x23d1f0000 (len 0x4000) [verified: Linux t8103.dtsi] | same as above | RO | RO | RW | ready role (pin 13 per the Asahi DT [verified: inh 4.1] vs H-5); RW only in `irq` (interrupt configuration) |

## 5. Data flows

### 5.1 Staged flow (what happens, in which gate)
```mermaid
sequenceDiagram
  participant H as Host (ehw4, loader)
  participant M as m1n1
  participant L as Layer (spi-windows)
  participant E as EDK2 test driver
  participant W as Windows (WatariSpiHid.sys)
  Note over H,M: G1 read-only day: ADT + PMGR reads only
  H->>M: proxy reads: ADT nodes, PMGR sio/sio_cpu/spi_p/spi3
  M-->>H: values (or stop on unpowered block)
  Note over H,W: G1b wel2.spi=probe: windows read-only, word whitelist
  H->>L: wel2.spi=probe --powered
  L->>E: FDT node, windows RO
  E->>E: read config/status words, pin levels; print table
  Note over H,W: G2/G3 wel2.spi=poll: writes
  H->>L: wel2.spi=poll --gate G2
  E->>E: set enable pin, SPI transfers: discovery, descriptors, key echo
  Note over H,W: G4 Windows Setup
  E->>E: quiesce at ExitBootServices (CS idle, ready IRQ masked)
  E->>W: SSDT device
  W->>W: D0 entry: reset pin, discovery, VhfCreate/VhfStart, poll timer
  W->>W: key -> VhfReadReportSubmit -> kbdhid -> Setup
  Note over H,W: G5 wel2.spi=irq: ready line and 617 as vSPI
```

### 5.2 One key press in `poll` mode (steady state)
```mermaid
sequenceDiagram
  participant T as WDF timer (period <= 10 ms)
  participant D as WatariSpiHid.sys
  participant C as spihid-ctrl
  participant K as spihid-core
  participant V as VHF
  T->>D: tick (passive level work item)
  D->>D: ready pin level (spihid-pin)
  alt ready asserted
    D->>C: cs(on), xfer(packet-size, tx idle bytes), cs(off)
    C-->>D: bytes or WSH_E_*
    D->>K: wsh_input_feed (decode, reassemble keyboard fragments, wsh_input_report)
    K-->>D: input report {iface, id, bytes} or error
    D->>V: VhfReadReportSubmit(keyboard child)
  else not ready
    D->>D: nothing (counter only)
  end
```
Whether polling without the ready line is acceptable (device answers an idle packet) is H-6 to measure; the ready pin is read-only in `poll` mode.

### 5.3 What the guest can reach
There is **no DMA path**: SPI3 is driven byte by byte through its FIFO; no buffer address is ever written to the controller (ADR spi-kbd-pio-no-dma). The CPU's stage 2 therefore covers every access the driver makes; nothing escapes it, unlike the DART path of watari-usb [hypothesis: the controller has a DMA mode, off after our init, which init verifies by reading it back, H-1].

## 6. Boundaries and contracts

| Boundary | Contract | Failure mode (and what the consumer does) |
|---|---|---|
| layer -> EDK2/Windows: `/watari-spi-kbd@23510c000` | `compatible = "watari,spi-kbd"`, `reg` (list of window base+length), `watari,mode` (`probe\|poll\|irq`), `watari,pins` (enable pin, ready pin, with the controller each is on), `watari,gsiv` (list: the vINTIDs allowed, empty unless `irq`), `watari,powered` (mask), `watari,layout` (ADT layout/country code or absent), `watari,regmap` (name of the register-map table, `v1`). No node means off | missing or malformed node: every consumer returns `EFI_NOT_FOUND` / `STATUS_NOT_FOUND`, prints `SPIKBD: no node`, boot continues unchanged |
| EDK2 -> Windows: SSDT device | `_HID` (our own ID, ADR spi-kbd-driver-model), `_UID`, `_CRS`: three `QWordMemory` windows (SPI3 is above 4 GB, so `Memory32Fixed` cannot be used [verified: R: `tools/check-dsdt-usb.py:219-220`]) and up to two `Interrupt` resources; `_DSD` properties: `wsh,regmap`, `wsh,layout` (optional), `wsh,mode` (`poll` only today), `wsh,ref-clk-hz`, `wsh,bus-hz`, `wsh,enable-res`, `wsh,ready-res` and the pin numbers | no SSDT: Windows sees no device (today's situation); a driver start with a missing resource fails with a named status |
| libraries -> callers | one C header each, callback struct `wsh_io`, closed error enum (DESIGN-IN-THE-SMALL 1) | a wrong register-map name or an unlisted offset: `WSH_E_REGMAP`, nothing is written |
| `ehw4` -> docs | one table: field, value, `[HW]` tag | an unpowered block: stop before the read, print the PMGR word |
| driver -> Windows HID | the device's own report descriptor (keyboard) through `VhfCreate`; `vhf` as lower filter | descriptor failing `wsh_hid_desc_check`: no child device is created, the driver stays loaded and reports a problem code |

## 7. Extension points (explicit)
| To add | How | Existing modules edited? |
|---|---|---|
| Another M1 MacBook (j313, other layouts) | one more row in the layer's window table and one more `regmap`/board-profile row; same driver | no (rows are data) |
| A different controller register map (M1 Pro/Max `t6000`, other SoC) | a new `wsh_regmap` table row and a `watari,regmap` value; `spihid-ctrl` reads offsets only from the table | no |
| Trackpad | a second VHF child created from the second interface of discovery; a new module `spihid-touch` (record decode, enable report) | `WatariSpiHid.sys` gets a child-creation call (documented: the driver is the glue), the libraries are not edited |
| Interrupt mode | already a mode (`irq`); the driver chooses polling or interrupt by the node's `watari,gsiv` list | no |
| EDK2 ConIn | a new module `WatariSpiKbdConInDxe` over the same libraries (ADR spi-kbd-edk2-conin) | no |

**Later (outside this design, listed so the seams are known):**

| To add | How | Existing modules edited? |
|---|---|---|
| Precision Touchpad, Fn layer | new modules over the decoded records; VHF child descriptors are data | no |
| MTP (M2 and later) | a different transport behind the same VHF glue: a new library `mtp-transport` that yields the same "input report" events to the driver glue | the driver picks the transport by the node's `compatible`; `spihid-*` unchanged |
| Runtime power (D3, sleep) | a PEP/PMGR design (outside this one); the driver's D0 entry already re-initialises from scratch | no |

## 8. Hand-over EDK2 to Windows (state diagram)
```mermaid
stateDiagram-v2
  [*] --> Off: wel2.spi=off (default)
  Off --> Probed: mode probe (reads only)
  Probed --> Reset: G2 gate, enable pin pulse
  Reset --> Discovered: handshake ok, descriptors accepted
  Discovered --> Echoing: G3, EDK2 key echo
  Echoing --> Idle: ExitBootServices quiesce (CS off, ready IRQ masked)
  Discovered --> Idle: no echo build
  Idle --> WindowsOwns: SSDT installed, driver D0 entry resets again
  Reset --> Failed: any error (printed, no SSDT)
  Discovered --> Failed: bad descriptor
```
Windows never relies on the state EDK2 left: D0 entry always pulses the enable pin and discovers again (state independence is the property that makes the EDK2 stage optional) [hypothesis: the reset pulse is enough to return the device to its boot state, H-6; measured at G2].
