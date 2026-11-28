<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): The M1-like bench is a QEMU device-model patch series (ADR-0001 of `m1-like-bench`, also the stack choice)

- Date: 2026-11-28 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/m1-like-bench/`.
- Builds on: `tools/qemu-watari/` (patches 0001-0003, issue #42, `re/qemu-aic-bench.md`).

## Context
`plat_m1` (Apple FIQ timer, fast IPI, Apple system registers, spin-table cores, S5L UART, watchdog) has run only on the real M1.
No bench exercises it: QEMU delivers timers and IPIs as GIC PPIs/SGIs and has none of the Apple registers
(`re/qemu-aic-bench.md`, "What is covered and what is not"). The layer runs at EL2, the highest level on this SoC (no EL3
[verified: `re/m3a-ehw0-measurements.md` row 5]). The bench has to give EL2 code an Apple-shaped CPU and SoC. Constraints:
8 GB bench Mac, one QEMU at a time, QEMU 11.1.2 already installed (Homebrew), and the 11.1.2 source tarball and the patched build
image are already on the data disk [verified: `ls` of `$WATARI_DATA/qemu-watari`, 2026-11-28: `dl/qemu-11.1.2.tar.xz`, `dl/qemu-11.1.2.tar.xz.sig`, `work.sparseimage`];
nothing may be downloaded without a confirmed backup; QEMU is GPL-2.0, the layer is MIT.

## Options
| Option | What it is | For | Against |
|---|---|---|---|
| **A. QEMU device-model patches** (out of tree, C) | A CPU model `watari-m1` (ID registers, E2H stuck, Apple system registers as `ARMCPRegInfo`), a FIQ hub, small devices, a `virt` option `m1-like`; one patch per concern next to 0001-0003 | The layer runs **unmodified** at EL2 on a CPU that answers like the M1; the FIQ line, the sysreg UNDEF/trap behaviour and the multi-core IPI are real CPU-model behaviour; reuses the patch pipeline and the AIC that already work | Needs a QEMU rebuild (about 25 min on 8 GB, no download); patches track one QEMU version; C inside QEMU is more work than C in a guest; a model written by us shares our assumptions (countered by ADR `draft-m1-bench-independence`) |
| B. Emulate the Apple pieces inside a test guest or EDK2 | The "hardware" is software running below the layer | No QEMU rebuild | **Not possible for the layer**: the layer is the highest privilege level, it executes the `mrs`/`msr` of Apple registers itself; nothing runs above it to answer them. A guest at EL1 can only emulate what the layer hands it, the opposite of the test. Rejected |
| C. Trap-and-emulate in a thin harness | Run the layer as an EL1 guest of a harness at EL2 and emulate its Apple register accesses there | No QEMU C code | The layer's own EL2 registers (HCR_EL2, VBAR_EL2, stage 2, `ICH_*`) would be virtualised: this needs nested virtualisation (FEAT_NV) from QEMU TCG [hypothesis: not available or not trustworthy in 11.1.2], FIQ routing to the layer's vectors would be fake, and what runs is no longer the layer at EL2. Rejected |
| D. Fork a ready-made Apple emulator | Use an existing M1/A12 QEMU fork | Maybe little effort | A download we may not take without backup and Marco's go; foreign licence and provenance (some are AGPL); its assumptions become ours; not cleanly separable. Rejected for provenance reasons (same rule as `tools/qemu-watari/README.md`) |

## Decision (proposed)
**Option A.** Patches 0004 and up in `tools/qemu-watari/patches/` (numbering continues the existing series), applied on the
pristine 11.1.2 tree by `tools/qemu-watari/build.sh`. Stack of the bench: **C11 inside QEMU 11.1.2** (QEMU's coding style, QOM
devices, `ARMCPRegInfo`), **AArch64 assembly and C for the guest checks** (extension of `el2/guest`, MIT), **bash + Python 3
standard library** for the harness (`tools/m1bench/`: run script, fact checker, report), run with `python3 -I`. No new
language, no new package, no tool beyond what `docs/INSTALLED.md` already lists (QEMU source tarball, ninja, dtc).
The Apple machine is `-M virt,...,m1-like=on` (a mode of the existing machine), not a new machine type: one patch
surface, and the working GICv3 `ICH_*` CPU interface and the AIC wiring are reused.

## Consequences
- The layer is tested **as built for the M1**: the FDT says `apple,aic`, so `plat_select` picks `plat_m1` by itself; no hook is added.
- Every QEMU rebuild is a scheduled "build window" (RAM: no other QEMU, no Windows VM during it).
- Maintenance cost: a patch rework per QEMU upgrade; mitigated by one concern per patch and the clean re-apply check (`build.sh --clean`).
- Steps that would need a **download**: none, as long as the tarball is in `$WATARI_DATA/qemu-watari/dl/` and its sha256 matches the value pinned in `tools/qemu-watari/build.sh:25-30` (the script checks only the sha256; the `.sig` file is stored but not verified, and verifying it would need the release signer's key, a possible download under the backup rule), and
  `work.sparseimage` is intact. A download (Time Machine backup first, Marco's explicit go) is needed only if one of them is lost or corrupted, or if a QEMU
  version change is wanted. The Homebrew QEMU stays the regression reference.

## Alternatives
See the table. Also not chosen: a new QEMU machine type `watari-m1` (larger patch, loses the working `virt` pieces).
