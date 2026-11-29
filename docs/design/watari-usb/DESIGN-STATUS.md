<!-- SPDX-License-Identifier: MIT -->
# DESIGN-STATUS: USB for Windows on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb` · Date: 2026-11-29 · Version: 0.1 · Status: draft (awaiting Marco's gate G0)
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md)
- ADR drafts: `docs/adr/draft-usb-dma-route.md`, `draft-usb-bringup-location.md`, `draft-usb-acpi-xhci-node.md`, `draft-usb-bypass-isolation.md`. The stack is imposed by the project (C11 freestanding, EDK2 `edk2-stable202608`, Python 3); `draft-usb-bringup-location.md` documents it for this subsystem and plays the role of ADR-0001.
- Documents deliberately not separate: ANALYSIS (its content is `re/usb-route.md` plus RISKS.md; the four-requirement assessment is below), a separate "decisions during review" section (no review feedback yet).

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
- Consistency: module names, mode names (`off|probe|host|dma`), gate names (G0-G5) and the 0x8000/0x10000 window lengths agree across documents; the Windows `_CRS` is 0x8000 bytes, the EDK2-stage stage-2 mapping is four granules (0x1_0000).
- Not run: no build, no test, no QEMU (this session writes documents only).

## Blocking questions
- (none)

## Non-blocking questions
- Q-1 Which Type-C port carries the proxy cable on Ciani's setup, and which controller is therefore free for the stick?
- Q-2 Does USB 2.0 host need `usb2phy`/pipehandler writes (decided by G2)?
- Q-3 `PNP0D10` or `PNP0D15` (decided by the xECP walk, M4)?
- Q-4 `_CCA` 1 or 0 (decided by the coherency probe)?
- Q-5 Is the window-release hypercall worth building (decided after G3)?
- Q-6 Does Marco want the optional layer canary (task U-22)?
- Q-7 Is a reduced-RAM USB mode (route (b)) acceptable at all, or should a failed bypass end the USB work for now?
