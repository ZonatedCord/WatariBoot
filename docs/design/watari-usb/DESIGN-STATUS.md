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

## Gate G5 design session (2026-12-14)
Documents: [G5-PRD](G5-PRD.md), [G5-ARCHITECTURE](G5-ARCHITECTURE.md) (also design patterns and interfaces), [G5-RISKS](G5-RISKS.md) (also analysis), [G5-TEST-STRATEGY](G5-TEST-STRATEGY.md), [G5-TASKS](G5-TASKS.md); ADR drafts `draft-usb-install-method.md`, `draft-usb-boot-firmware.md`, `draft-usb-disk-guard.md`. Stack unchanged (imposed; no new ADR-0001).

- [x] 1. Discovery · [x] 2. Analysis · [x] 3. Stack (imposed) · [x] 4. Architecture · [x] 5. Patterns · [x] 6. Design-in-the-small · [x] 7. Test strategy · [x] 8. PRD · [x] 9. Self-review · [x] 10. Report
- Quality gates: maintainability pass, reproducibility pass (Windows first boot is tested by behaviour, not byte equality), modularity pass, extensibility pass.
- One independent review on 2026-12-14 (commit 5054ede): FAIL on data-loss holes; 14 findings fixed in the following commit, **not re-reviewed**. Web facts from third parties are tagged [hypothesis]. Nothing was built or run.

### Blocking questions (for the design)
- (none; the questions below block hardware steps, not the no-hardware tasks)

### Questions for Marco (G5)
- Q5-1 Install method: build the image on the bench and only boot it on the M1 (recommended), instead of installing on the M1?
- Q5-10 G3 is now read-only, so the 64 MB write copy that the issue #103 plan places at G3 moves to G5a. Agreed? And should G5a run before G4, so that the write-direction coherency is measured before Windows writes anything?
- Q5-2 Target disk and Apple-partition policy. Issue #103 records Arthur's 128 GB partition as the install target (conditions: NAS Time Machine and a copy of `WatariBoot-data` checked first; Marco shrinks the APFS container; never the whole disk). The guard of this design refuses that disk. Change the plan to a dedicated disk (recommended: a BOT stick for G3/G5a, a small SSD for G5b), or weaken the guard? Until answered, the refusal applies.
- Q5-3 Accept the EDK2 stock USB stack in a separate `--usbboot` firmware?
- Q5-4 May the layer read (never write) the DART `ERROR` registers periodically and print on the panel (U-42)?
- Q5-5 Is a host re-push at every Windows restart acceptable, or should standalone boot (a persistent change to the boot chain) get its own design?
- Q5-6 Which Mac writes the image to the disk, and which disks can be bought or erased?
- Q5-7 The approval of bypass reads "gate days G3 and the first install". Does it cover G5a (write test), G5b (boot and first boot) and G5c, as this design infers? G5d needs a new decision in any case.
- Q5-8 Is editing documented registry settings in an offline Windows image on the bench acceptable under F-01 (configuration only, no binary analysis)?
- Q5-9 Should the G4 text "read-only media" be corrected to "disposable stick", since nothing enforces read-only?

## Gate G3 code (task U-1, 2026-12-21): bench only, nothing run on hardware
What exists: layer mode `dma` in a test build only (`make -C el2/boot chain-usbg3`, `wel2.usb=dma wel2.usb.gate=G3`), loader `--gate G3 --usb dma`, firmware `tools/build-edk2-m1.sh --usbg3` with `WatariUsbRoReadDxe`, bench `tools/m1bench/run-usb-g3.sh`.

Deviations from the design:
- One module (`WatariUsbRoReadDxe`) does the DART step, the host init (it reuses `WatariDwc3HostCore.c`), the NonDiscoverable registration and the read. `gWatariDmaRouteProtocolGuid` and the separate modules are not built.
- No `UsbKbDxe` (FR-7 lists it): there is no USB keyboard to try (G3a skipped).
- The read is not a ReadyToBoot notification: the boot manager of this test build calls it after `ConnectAll`, at TPL_APPLICATION (`WatariM1BootManagerLib`, compiled in only with `-D WATARI_M1_USB=TRUE`; production has no such code). Only there do EDK2's hub timers run. The driver waits up to 30 s for a mass-storage interface, plus 3 s with no new interface, so a stick behind hubs is found [verified: bench, two nested `usb-hub`, 2026-12-21]. The stick behind a dock is on the M1's real high-speed hubs; QEMU's `usb-hub` is full speed only [hypothesis: EDK2 handles the real ones].
- After the read the driver disconnects the controller (XhciDxe halts and resets it) and removes the xHCI handle's protocol; the line `USB: stop ... halted` shows it. The DART bypass bits stay set until power off. If the line says `NOT HALTED: POWER OFF`, or never appears (a hang), power the M1 off after the photo (rule for the H-3 abort list).
- With several mass-storage devices (a card reader in a dock) the first one with a readable medium is read; its `vid:pid` is on screen. Check it is the intended stick.
- `WatariXhciRingCore.c` only reads the event ring for evidence; the rings are built and run by EDK2's `XhciDxe`. The event totals are lower bounds (the ring wraps).

New hypotheses (only the M1 can answer them):
- [hypothesis] Writing a stream's TCR as exactly `0x1100` (translate bit cleared) is the right bypass setting; no public statement says what a set translate bit does next to the two bypass bits.
- [hypothesis] A 0x8000-byte BAR is enough for the registers `XhciDxe` touches on the M1's DWC3 (doorbells and runtime offsets come from its capability registers).
- [hypothesis] The M1 reports `HCCPARAMS1.AC64 = 1`; the driver stops if not.
- [hypothesis] The M1's DART is in a state the verdict accepts (not locked, bypass supported, streams 0/1 enabled).
- The coherency probe cannot fail on the bench: QEMU TCG has no caches. Its PASS there shows only that the probe runs.

Open for Marco: the coherency probe wants block 2048 of the stick filled with `0x55` (`tools/m1bench/usb-g3-stick.py` makes such an image). Writing that image to a real stick erases it and is a separate, confirmed step; without it the probe line says `NO-PATTERN` and the read checks still work against a hash of the stick's first 64 MiB taken on the Mac. The steps are in `docs/procedures/m3a-day6.md` section 4b (task H-3: firmware `473e464`, bundle `day6b-usbg3`, not run on hardware).

## U-45: scratch stick image tool (2026-12-21), host only, nothing written to any disk
`tools/usb-install/make-scratch-image.py` builds the G3/G5a stick image as a regular file; `tools/usb-install/wtag.py` is the tag/GPT validator (host reference for the U-32 classifier fixtures); tests `tools/usb-install/test_make_scratch_image.py` (15 tests, `python3 -I`, pass). Layout and decisions:
- Order data, tag, scratch (G5-ARCHITECTURE 4.2 lists tag first, but the G3 reader probes LBA 2048 for a `0x55` block, `PATTERN_LBA` in `WatariUsbRoReadDxe.c`; the first partition therefore starts at LBA 2048 and is the data partition) [verified: source `WatariUsbRoReadDxe.c` line 60, `docs/procedures/m3a-day6.md` section 4b]. The tag is found by type GUID, not by position [hypothesis: the U-32 classifier scans all entries, as 4.1 says "exactly one tag partition"].
- Data partition: first block all `0x55`, the rest the SHA-256 counter stream of the bench stick (seed `0x57415241`), so the G3 reader's block 0 (`0x55AA`, protective MBR) and 64 MiB region checks work; `--full` gives data 63 MiB so LBA 0..64 MiB is all non-zero, tag 1 MiB, scratch 1536 MiB (sparse) = 1603 MiB [4.2 says "at least 1.5 GiB"].
- Tag sector (4.1/4.2): ASCII `WATARI-TARGET 1 <uppercase GPT disk GUID>`, no newline, zeros to 512 bytes; the validator requires the whole sector to match, so every byte change is refused (`DiskUntagged`). Verdict order as in 4.1.
- Disk and partition GUIDs: first 16 bytes of SHA-256 of `WATARI-U45 | seed | label`, version-4 bits set; types from the 4.1 table.
- The four Windows type GUIDs remain [hypothesis] as in 4.1; unchanged here. Not done: the C classifier (U-32); a run against the real G3 bench (`run-usb-g3.sh` still uses `usb-g3-stick.py`).

### U-45 review: checks for the C classifier (U-32)
Beyond 4.1, the classifier should decide on (the Python reference `wtag.py` does not yet check the first four): tag partition size (1 MiB, [hypothesis]); unique partition GUIDs; protective MBR start LBA 1 and size fields; nonzero unused entries (a gap in the array); partitions inside `FirstUsable..LastUsable` and not overlapping (done in `wtag.py`); the entry array outside the usable area (done).

## U-32a: `WatariDiskClassify` portable library (2026-12-21), host only, nothing written to any disk
- Files: `edk2-apple/WatariM1Pkg/Include/Library/WatariDiskClassifyLib.h`, `.../Library/WatariDiskClassifyLib/WatariDiskClassify.c` (freestanding C11, MIT, no libc, no allocation; the caller passes a `WDC_WORK`), tests in `.../WatariDiskClassifyLib/tests/` (`make -C <dir> test`: Homebrew clang, `-Wall -Wextra -Werror`, ASan/UBSan, a freestanding build with a no-undefined-symbols check). The design names the module `WatariUsbDiskGuardLib` and a `WATARI_GPT_VIEW` input (4.1); U-32a instead reads through a callback `read(ctx, lba, count, buf)` (the task's choice) and has no write callback. The EDK2 `.inf` wrapper is not written (needs a library class and a build we cannot run here); it belongs to U-32b with the mass-storage driver [hypothesis: trivial].
- Verdicts as 4.1 and as `wtag.py`: unreadable, foreign, untagged, approved; foreign wins over a valid tag (first test: APFS partition with a valid tag is `DiskForeign`). Any read error is `DiskUnreadable`.
- Tests [verified: run 2026-12-21]: `test_classify` 2472 checks (an in-memory image, 49 mutation cases, every tag-sector byte with two values, a failure injected into every single read, truncated and shorter-than-table disks, zero/tiny sizes, 4096-byte blocks, no callback, blank and garbage disks); `crosscheck.py` 1953 fixtures built with `make-scratch-image.py` plus mutations, C verdict equal to `wtag.py` on all, all four verdicts exercised. `python3 -I tools/usb-install/test_make_scratch_image.py`: 23 tests pass (6 new).
- The four U-45 review checks, decided fail-closed, in both C and `wtag.py`: (1) tag partition must be exactly 1 MiB (2048 sectors), else `DiskUntagged` [hypothesis: 1 MiB from 4.2]; (2) unique partition GUIDs must be nonzero and pairwise different, else `DiskUnreadable`; (3) protective MBR entry 0 must have start LBA 1 and size `min(disk - 1, 0xFFFFFFFF)`, entries 1-3 all zero bytes (this also catches hybrid MBRs), else `DiskUnreadable`; (4) an unused entry (zero type GUID) must be all zero bytes, else `DiskUnreadable`. A gap in the array (an empty entry between used ones) is legal and stays approved [hypothesis: the UEFI spec allows it; 4.1 does not ask to refuse it].
- Extra tightening, same in both: exactly 128 entries of 128 bytes (was up to 1024 in `wtag.py`; every disk the project makes or Windows/Linux/macOS create uses 128, and a fixed array needs no allocation) [hypothesis: no real target disk has another count]; `FirstUsable <= LastUsable < disk size`; entry array must fit on the disk; block size must be 512.
- Remaining of U-32: `WatariUsbMassStorageDxe` (guarded copy of UsbMassStorageDxe: no Block I/O unless approved, writes refused until the final decision) and `WatariUsbDiskGuardDxe` (exactly one approved disk), with their fake-device write-log host tests, and the `.inf`.

### U-32a review fixes (2026-12-21)
- The entry-array bound is now compared before any addition (`EntLba > Total - 1 - 32`), so an untrusted `EntLba` such as 2^64-10 cannot wrap; every other LBA sum is on values already bounded by `Total`. The array may not cover LBA 1 or the last LBA. The backup header must have `AlternateLBA == 1` and its own entry array (not the primary's). Mirrored in `wtag.py`; new C and cross-check fixtures.
- **Contract for U-32b:** the read callback must bounds-check (`lba <= TotalLba && count <= TotalLba - lba`, else nonzero); the library only asks for LBAs below `TotalLba`, but the callback is the last line of defence. The host test callback does this and counts violations. Stated in `WatariDiskClassifyLib.h`.

### U-35 overlap test, host part (2026-12-21)
- `el2/tests/test_usb_windows.c` (`t_windows_clear_of_ans_sart`, `t_overlap_checker_detects`) and `test_usb_windows_g3.c` (`t_g3_clear_of_ans_sart`): every window of the table (both controllers) and every selection in modes off/probe/host/dma (G3), all powered masks, is checked against the t8103 `ans`/`sart` ranges of the fixture `el2/tests/fx_t8103_adt.h`. The negative self-test feeds deliberately overlapping fake windows (exact, edge, straddling, a table row moved onto sart) and requires detection.
- Fixture values (ans ASC 0x277400000/0x4000, ans NVMe 0x27bcc0000/0x40000, sart 0x27bc50000/0x10000) come from `tools/m3a/ehw2.py` and `test_ehw2.py` [verified: repo]; the cross-check against Asahi's t8103.dtsi was **not re-read** in this task [hypothesis].
- Not done: the `wel2.usb.gate=G5` part of U-35 (needs the QEMU matrix); no layer code changed.

## U-37: `tools/usb-install/write-image.py` (2026-12-21), host only, never run on a disk
- Files: `tools/usb-install/write-image.py`, `test_write_image.py` (35 tests, `python3 -I`, pass; `test_make_scratch_image.py` 24 pass). `wtag.py` got one small refactor: `classify_fileobj(f, size)` (same logic as `classify(path)`, which now calls it) so the verdict is reused for an opened target, not duplicated.
- Rules as G5-ARCHITECTURE 4.3/4.4: dry run default; real write = `--write` AND typed `<size bytes> <model>`; exit 0/1/2. Blank = first and last MiB zero, and the confirmation carries the exact sentence of 4.3. Non-blank untagged NTFS/exFAT/unknown (`non-blank-unreadable`), Linux or other foreign type (`foreign`), untagged GPT (`untagged`), any Apple type including with a valid tag (`apple`; Q5-2 default refuse, constant `APPLE_POLICY`, no flag) are refused with no override. The image must itself be `DiskApproved`.
- Device path (`/dev/diskN`, `/dev/rdiskN` only) goes through `device_facts()` using `diskutil info/list -plist` (replaceable function `diskutil_plist`; tests inject fake plists): whole disk, external, USB, not synthesized/virtual, not the disk of `/`, no mounted volume (the tool never unmounts), exactly one external disk, size known. A missing `Internal` key counts as internal. The key names (`Internal`, `BusProtocol`, `VirtualOrPhysical`, `APFSContainerReference`, `ParentWholeDisk`, `TotalSize`, `MountPoint`, `WholeDisks`) are [hypothesis: from memory of diskutil output; to check on the real Mac in U-43, by reading, not by running this tool].
- Defaults chosen where the design is silent [hypothesis]: (1) a target larger than the image is allowed; the backup GPT is rebuilt at the target's last LBA (primary header, protective MBR size and backup recomputed, CRCs fixed), because the classifier requires the backup at the last LBA; equal size gives the image byte for byte (tested). The image's own backup copy is not copied. (2) Confirmation text is `<size in bytes> <model>`. (3) A mounted volume is refused, not unmounted. (4) The write is followed by a read-back hash comparison per region and a fresh classification of the target (must be `DiskApproved`).
- Writes: one class `GuardedWriter.write_at` with a byte allow-list equal to the plan's regions; a write outside raises `write-outside-allow-list` (tested).
- Not done: a run on a real device (forbidden for agents); the reviewed procedure U-43.

### U-37 review fixes (2026-12-21)
- Before opening, the target is looked at again (facts and classification); size, model, kind or verdict changed gives `target-changed`, exit 1, nothing written. The write open is `os.open(O_RDWR|O_NOFOLLOW|O_EXLOCK where present)` followed by `fstat` (char device for a device target, regular file for a file target).
- `allow_abbrev=False`; a real write also needs a tty (`stdin_is_tty`, replaceable in tests). Device logical block size must be 512 (`DeviceBlockSize`, missing counts as wrong). `GuardedWriter` refuses ranges past the target size. `F_FULLFSYNC` where available, fsync errors propagate to exit 1. Write order: MBR, entries, body, backup GPT, **primary GPT header last**.
- The boot-disk check alone is not sufficient (the system volume sits in a synthesized APFS container whose parent disk differs from the physical one); the synthesized, Apple-partition and mounted refusals cover it, the boot check is only one more layer. The diskutil key names stay [hypothesis], to be checked in U-43 by reading.

## U-32b: guard core, guard DXE, guarded mass-storage copy (2026-12-21), host tests only, no device touched
- **Core** (portable, MIT, no EDK2 types/libc/allocation): `edk2-apple/WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe/WatariUsbGuardCore.{h,c}`. `WGC_UNIT` = one unit: `WgcUnitInit` classifies with `WatariDiskClassify` through a bounds-checking read wrapper, records the identity (size + disk GUID from LBA 1 + device path bytes, `WGC_IDENT`); `WgcUnitWrite` is the **only** path to the device's write callback. `WGC_GUARD` = final decision (states Collecting, Approved, Refused; Refused is latched, no way back).
- **State machine:** Collecting; `WgcGuardDecide(settled=0)` stays Collecting (nothing latched, nothing approved); `settled=1` with exactly one device, exactly one mass-storage interface, no hub/other interface, exactly one unit, verdict approved gives Approved; anything else Refused with a reason. After the decision any new device, interface or unit, any removal, a revoke (unit saw a changed disk) or `WgcGuardRefuse` (bus never settled) gives Refused and clears the approval. A write needs: unit approved by the classifier and not invalidated; device size equal to the approved size (else the unit invalidates itself and revokes the guard); guard approves exactly this identity; range check; LBA 1 re-read before every write and its GUID equal (a swapped disk of the same size is caught; a failed re-read refuses that write only).
- **Tests** [verified: run 2026-12-21]: `make -C edk2-apple/WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe/tests test`: 122 checks, ASan/UBSan, freestanding build with an undefined-symbol check; fake device = memory copy of regular-file images (`gen_fixtures.py`, via `make-scratch-image.py` and the classifier cross-check mutations) with a write log and an out-of-range-read counter. Covered: no write before approval (nothing reported, reported, not settled), write after approval is logged exactly once, refused disks (APFS+tag, untagged NTFS, damaged primary, damaged backup) never write even with a hostile always-yes approval callback, zero / two / five devices, device before settle, late device / late interface / late unit / removal after approval, hub, composite, no unit, two units, two mass interfaces, interface number past the mask, approved unit without identity, identity binding (size, GUID, path, path length, other path of the same image), size change, disk swapped for another of the same size (latched, swapping back does not restore), failed GUID re-read, argument errors, read faults at 40 LBAs. Mutation check: removing the approval call, the GUID re-read, the size check or the late-device rule each makes tests fail.
- **EDK2 glue (written, not built into any flavour):** `WatariUsbDiskGuardDxe.{c,inf}` (census over UsbIo handles with a USB device-path node, 1 s timer rescan, `Decide` waits for a 5 s unchanged census [hypothesis: value from bench], prints `USB: disk REFUSED (<reason>)` / `USB: disk approved`, installs `gWatariUsbDiskApprovedProtocolGuid` only on approval; halting is left to the caller); `Include/Protocol/WatariUsbDiskGuard.h`; `WatariM1Pkg.dec` has the two protocol GUIDs and the library class `WatariDiskClassifyLib`; `Library/WatariDiskClassifyLib/WatariDiskClassifyLib.inf` added.
- **Guarded copy:** `Drivers/WatariUsbMassStorageDxe/` from `MdeModulePkg/Bus/Usb/UsbMassStorageDxe` of `edk2-stable202608` (all .c/.h, upstream headers kept; the .inf, .uni files are not copied; new FILE_GUID). Changed, all marked "WATARI U-32b": `UsbMass.h` (include + `WGC_UNIT GuardUnit` in `USB_MASS_DEVICE`), `UsbMassImpl.c` (classify before Block I/O in `UsbMassInitNonLun` and `UsbMassInitMultiLun`, an unapproved unit is freed and gets no Block I/O; the write in `UsbMassWriteBlocks` calls `UsbMassGuardWrite`, so `EFI_WRITE_PROTECTED` until approved; declarations and a header note); new `UsbMassGuard.c` (raw-read callback, the only WRITE call in the driver, approval/revoke callbacks to the guard protocol). The stock driver installs no `WriteBlocksEx`/Block I/O 2, so there is nothing else to guard [verified: source]. A unit with no media is refused (no later hot-media support).
- **Syntax check:** all the .c files compile with `-fsyntax-only -Wall` for aarch64 against the EDK2 headers of the data disk, with a stub AutoGen.h kept outside the repo (no build, no link, no INF/DSC processing) [verified: run 2026-12-21]. The `.inf` files are untested.
- **Open [hypothesis]:** the root hub's UsbIo has no USB node in its device path (skipped by the census); the mass-storage unit is reported before the 5 s settle ends (else refused as "no unit"); the allowed Windows GUIDs from 4.1 are still unchecked.
- **For U-33:** add the three modules (`WatariDiskClassifyLib` as a library class mapping in the .dsc, `WatariUsbDiskGuardDxe`, `WatariUsbMassStorageDxe`) to the `--usbboot` flavour only, plus the fdf entries; build check that stock `UsbMassStorageDxe` is absent; check the `.inf` files and the relative `../WatariUsbDiskGuardDxe/` sources under the real build; U-34/U-40 callers must call `Decide`, halt on `EFI_ACCESS_DENIED`, and check `StillApproved`.

### U-32b review fixes (2026-12-21)
- DXE: `Decide` does its final `Scan` + `WgcGuardDecide` at TPL_CALLBACK as one step; `ReportUnit`, `IsApproved`, `Revoke`, `StillApproved` and the wait loop's counter updates also raise to TPL_CALLBACK, so the 1 s timer cannot interleave. The 30 s wait ends early on a latched refusal.
- Core: `WgcUnitWrite` takes `CurBlockSize`; anything but the recorded 512 invalidates the unit and revokes the approval **before any read** (the 512-byte stack buffer cannot overflow); `UsbMassGuardWrite` passes `BlockIoMedia.BlockSize`. Test: same LBA count, block size 4096.
- Census: `DeviceKey` returns -2 for a malformed or oversize path (also a USB interface without a device path) and the DXE then refuses (`WgcrMalformedPath`), never treating it as the root hub; more than 32 UsbIo handles refuse instead of being dropped. The core also compares the full path bytes behind the FNV-64 key (`WgcGuardInterfaceP`, `WgcGuardUnitP`; a mismatch refuses with `WgcrKeyCollision`). 11 new host checks (133 total).
- **Rule for U-38 and every firmware-side write:** a write after approval must never touch GPT LBA 1 or the last LBA (the guard re-reads the disk GUID at LBA 1 before every write and revokes the approval on a mismatch). No exemption; the write test uses the scratch partition only.
