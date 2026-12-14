<!-- SPDX-License-Identifier: MIT -->
# DESIGN-STATUS: USB for Windows on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb` · Date: 2026-11-29 · Version: 0.1 · Status: G0 approved 2026-11-29; G1 and G1b prepared
- Gate G0: **approved by Marco on 2026-11-29** (approval given in chat; this line records it).
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md)
- ADR drafts: `docs/adr/draft-usb-dma-route.md`, `draft-usb-bringup-location.md`, `draft-usb-acpi-xhci-node.md`, `draft-usb-bypass-isolation.md`. The stack is imposed by the project (C11 freestanding, EDK2 `edk2-stable202608`, Python 3); `draft-usb-bringup-location.md` documents it for this subsystem and plays the role of ADR-0001.
- Documents deliberately not separate: ANALYSIS (its content is `re/usb-route.md` plus RISKS.md; the four-requirement assessment is below), a separate "decisions during review" section (no review feedback yet).

## Revision 2026-11-29 (independent review of b35270a, fixes F-1..F-18)
Gate table is now G0, G1, G1b, G2, G3, G4, G5. G1b is `wel2.usb=probe` on hardware (read-only windows) and shows the post-hand-over DART verdict before G2. The gate wording is "the mode is the gate": stage 2 stops a lower mode from doing more, the loader scans the full boot-argument string, the layer needs a `wel2.usb.gate=` token; none of this replaces Marco's approval. G2 keeps Run/Stop at 0 and registers no xHCI; if the DART is already in bypass the isolation acceptance moves to G2. Power gates are per block from the ADT (host and loader). The release call (narrow DWC3, unmap DART at ExitBootServices) is part of G4. Findings F-3..F-18 are folded into the documents.

## Fasi
- [x] 1. Discovery: done (brownfield: `re/usb-route.md`, `re/m3b-usb-display-windows.md`, the bench design, the layer and EDK2 packages read)
- [x] 2. Analysis: done (RISKS.md, PRD sections 2 and 11; research already verified in `re/usb-route.md`)
- [x] 3. Stack recommendation: done (imposed stack, ADR bringup-location)
- [x] 4. Architecture: done
- [x] 5. Design patterns: done
- [x] 6. Design-in-the-small: done
- [x] 7. Test strategy: done
- [x] 8. PRD assembly: done
- [x] 9. Self-review: done (below)
- [x] 10. Report: done (in the session reply)

## Quality gate
- Mantenibilita: pass. Each of the six modules has one stated responsibility; closed error set with panel strings; one naming scheme; register offsets in one header with source tags.
- Riproducibilita: pass. Pinned QEMU/EDK2, fixed seed `0x57415241`, fake MMIO with virtual time, fixtures with a source header, no step that depends on one machine; hardware steps have preconditions and a photo-able result line.
- Modularita: pass. Dependency graph acyclic (ARCHITECTURE 2.3); contracts are an FDT node and two protocol GUIDs; the layer knows nothing about xHCI.
- Estensibilita: pass. ARCHITECTURE 7 lists six extension points; route (b), ATC1, USB 3, PD controller need new rows or modules; the `watari,route` branch is built in now so route (b) edits no existing module.

## Mechanical checks (run in self-review)
- No open-placeholder markers; no empty section; every document opens with the header block and the SPDX line.
- FR/NFR traceability: FR-1 ehw3 · FR-2/3/9 usb-windows · FR-4/11 WatariDartDxe · FR-5/6 WatariDwc3HostDxe · FR-8 WatariUsbSsdtDxe · FR-10 all DXE modules · FR-3 WatariUsbPlatformLib. FR-7 (build flag), FR-12 (bench subsystem), FR-13 (loader) and FR-14 (Windows enumeration, a system result) map to configuration and tooling named in ARCHITECTURE 3, not to a seventh module. NFR-1..4 map to the whole module set, NFR-5 to usb-windows and the gates, NFR-6 to usb-windows, NFR-7 to DESIGN-IN-THE-SMALL 5.
- Consistency: module names, mode names (`off|probe|host|dma`), gate names (G0, G1, G1b, G2-G5) and the 0x8000/0x10000 window lengths agree across documents; the Windows `_CRS` is 0x8000 bytes, the EDK2-stage stage-2 mapping is four granules (0x1_0000).
- Not run: no build, no test, no QEMU (this session writes documents only).

## Blocking questions
- (none)

## Non-blocking questions
- Q-1 Which Type-C port carries the proxy cable on Ciani's setup, and which controller is therefore free for the stick?
- Q-2 Does USB 2.0 host need `usb2phy`/pipehandler writes (decided by G2)?
- Q-3 `PNP0D10` or `PNP0D15` (decided by the xECP walk, M4)?
- Q-4 `_CCA` 1 or 0 (decided by the coherency probe)?
- Q-5 Does Marco accept the window-release hypercall (part of the G4 configuration), or is a static window list enough?
- Q-6 Does Marco want the optional layer canary (task U-22)? **Built, off by default** (`wel2.canary=1` turns it on; see ARCHITECTURE section 4.1). Whether to enable it on the first G3 / install runs stays Marco's decision.
- Q-7 Is a reduced-RAM USB mode (route (b)) acceptable at all, or should a failed bypass end the USB work for now?

## P-4c: the two test drivers use WatariUsbPlatformLib for shared helpers (2026-12-14)
Scope moved to `WatariUsbPlatformLib` (behaviour unchanged): the big-endian cell readers (`WatariUsbReadBe32/Be64`), the device-memory window mapping (`WatariUsbMapWindow`, the identical GCD sequence both drivers had), the MMIO access (both drivers' read/write/delay adapters now call `WatariUsbRealOps ()`), and the compatible string (`WATARI_USB_COMPATIBLE`; the drivers' old `WATARI_USB_NODE` macro clashed with the lib's struct of that name). One deliberate micro-difference: `WatariDwc3HostDxe` writes now go through the lib's `Write32`, which adds a DSB after each store (order and values of the register accesses are unchanged; the probe never writes).
Deliberately NOT moved: `WuplParseNode` / `WatariUsbGetNode`. The drivers keep their own FDT lookups because the three parsers differ on purpose: the probe does not check the root cells and does not refuse duplicate or unterminated names (it stops at `NameOff >= NamesSize`), maps a failed window and continues; the G2 driver refuses with the core's strings (`refused node-bad-cells|node-bad-reg|node-bad-names|node-dup-name`, `mode-not-host`, `powered-incomplete`, `window-missing|window-bad`), defaults a missing `watari,ctl` to 0 and aborts on a failed DWC3 mapping; the lib's parser is stricter (errors on missing ctl, unterminated names). Routing them through it would change accepted inputs and panel text. This is for G3 (new driver code), not for the frozen G2/G1b drivers.
Build: `tools/build-edk2-m1.sh` check 2 scans every built module and library directory, so in `--usbprobe` / `--usbhost` builds the library (name contains `Usb`) is filtered out of the list; a production build links no USB module, so the library is not built there (verified: not in `built-modules.txt`).
