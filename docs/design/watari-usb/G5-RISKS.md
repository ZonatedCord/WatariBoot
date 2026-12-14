<!-- SPDX-License-Identifier: MIT -->
# RISKS and analysis G5 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb`, gate G5 · Date: 2026-12-14 · Version: 0.1 · Status: draft
- Linked documents: [G5-PRD](G5-PRD.md) · [G5-ARCHITECTURE](G5-ARCHITECTURE.md) · [G5-TEST-STRATEGY](G5-TEST-STRATEGY.md) · [G5-TASKS](G5-TASKS.md) · base [RISKS](RISKS.md) (R-1 to R-17 still apply)
- Scale: probability and impact L/M/H. Probabilities are [hypothesis] judgements.

## 1. Risks

| ID | Risk | P | I | Detection | Mitigation |
|---|---|---|---|---|---|
| R5-1 | The image is written over the wrong disk on a Mac (development Mac or the host Mac) | M | H | refusal rules, dry run | ARCHITECTURE 4.3; Marco only; no runnable erase commands in documents; no other external disk attached |
| R5-2 | A disk with data is plugged into the M1 and written by the firmware or by Windows | L | H | guard line on the panel | classification before Block I/O, writes refused until approval, exactly one disk, SSDT withheld in every flavour; policy for Arthur pending Q5-2 |
| R5-3 | Internal NVMe written | L | H | host test on windows vs ADT | ARCHITECTURE 2.8 |
| R5-4 | Bypass does not carry 36 bits or `AC64 = 0`: no DMA at all (R-1) | M | H | G3 | G5 is blocked; DART driver session |
| R5-5 | Coherency wrong in the write direction: silent corruption on the medium | M | H | G5a verified on a Mac | two-direction probe; no G5b before it |
| R5-6 | Stray DMA write damages RAM, then Windows writes the damaged data to disk | L | H | canary, DART error check | disposable target; canary on (Q-6) |
| R5-7 | `INACCESSIBLE_BOOT_DEVICE`: boot-start set incomplete | M | M | bench U-30, then panel at G5b | find the set on the bench; change one thing per attempt |
| R5-8 | USBXHCI or the storage driver fails on this DWC3 core (R-7) | M | H | G4, G5b | BOT device first; the bugcheck screen is the evidence |
| R5-9 | Disk disappears during writes: power, cable, selective suspend, port state lost on controller reset | M | M | bugcheck | no suspend settings; low-power device; do not touch the cable; disposable target |
| R5-10 | After a watchdog reset the port gives no VBUS and the disk does not return | M | M | first restart of G5b | unplug and replug before the host re-push; if that fails, tipd work is a new design |
| R5-11 | First boot stops at a screen that needs input | M | M | bench run with no input devices | unattended answer file proven on the bench without keyboard or mouse |
| R5-12 | An interrupt storm limiter (pirq-guard) trips under legitimate disk load and masks IRQ 777 | L | M | guard counter line | measure the rate on the bench before enabling a budget (U-41) |
| R5-13 | USB 2.0 throughput makes first boot so long it looks hung | M | L | disk LED, soak timing | 15-minute no-progress abort rule; an SSD shortens it |
| R5-14 | Unclean stop (layer halt, power button) damages NTFS | M | L | chkdsk on the bench | disposable target; image can be rewritten |
| R5-15 | Flash sticks reporting "removable" behave differently (page file, updates) [hypothesis] | M | L | bench with `removable=on` | prefer a device that reports a fixed disk |
| R5-16 | The bench agrees with our assumptions and hardware does not (common-mode, R-12) | H | M | labels "bench-consistent" | gates; one variable per hardware step |

## 2. Dependencies and maturity
| Dependency | State on 2026-12-14 |
|---|---|
| G2 host init on hardware | implemented and bench-tested, not run on the M1 [verified: R: `docs/STATUS.md`] |
| G3 code (`WatariDartDxe`, `dma` mode) | not written; night task U-1 of `ralph/TASKS-kbd.md` |
| `WatariUsbSsdtDxe` | not written; template and checker exist |
| G4 on hardware | not run |
| Keyboard driver | designed, not built |

## 3. The four required qualities
- Maintainability: each new module has one task; decisions are pure functions; pass.
- Reproducibility: inputs pinned by hash and manifest; the Windows first boot itself is not deterministic and is tested by behaviour; pass with that stated limit.
- Modularity: acyclic; host tools share only a file format; pass.
- Extensibility: ARCHITECTURE section 6; the two edits to existing modules are justified in section 3; pass.

## 4. Debt taken knowingly
Bypass for every G5 run; no `ERROR` watch unless U-42 is approved; tethered restart; BOT only in firmware; an unsupported Windows configuration (USB boot).

## 5. Findings about the existing design
- G4 says "no write by Windows to the stick in the first run (read-only media)". Nothing in the design enforces read-only: Windows writes to a mounted volume unless the medium itself is write-protected [hypothesis]. Treat the G4 stick as disposable.
- The base coherency probe tests only one direction (ARCHITECTURE 2.2). G3 writes nothing, so the write direction is first measured at G5a.
- EDK2 `PartitionDxe` repairs a damaged GPT by writing to the disk (`Gpt.c` lines 146-185). Any test firmware with the stock mass-storage driver can therefore write to a disk on connect; this design forbids that driver in every flavour, and G3 exposes no Block I/O at all.
- G4 of the base design installed the SSDT from a firmware without a USB stack; with the guard rule it needs the `--usbboot` firmware.
- The optional release call (U-19) is not needed for G5 and must not unmap anything the boot flavour still reads at `ExitBootServices`.

## 6. What would make us stop
A foreign disk ever approved; a checksum mismatch at G5a that both DMA types share; two unexplained SoC resets.
