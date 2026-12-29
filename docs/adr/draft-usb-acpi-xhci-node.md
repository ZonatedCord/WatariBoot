<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): The xHCI node for Windows: SSDT, IDs, resources, `_CCA` by measurement

- Date: 2026-11-29 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/watari-usb/`.
- Context documents: `re/m3b-usb-display-windows.md` section 4, `re/usb-route.md` section 4, `docs/design/watari-edk2-m1/DESIGN.md` 9.2 (DSDT v0), `edk2-apple/WatariM1Pkg/AcpiTables/Dsdt.asl` (its comment lists "xHCI" as deliberately absent).
- **Does not approve USB bring-up or DMA.** The SSDT is installed only after the bring-up succeeded, so it cannot appear before gates G2 and G3 passed.

> **Correction 2026-12-29 (F-60):** decision 2's private `_HID` with the standard ID in `_CID` does not work: Windows binds no driver. `_HID` is now `PNP0D10`/`PNP0D15` itself and there is no `_CID`. The check of decision 6 is done on the M1-like bench.

## Context
Windows enumerates an SoC xHCI from ACPI: a vendor `_HID`, a `_CID` of `PNP0D10` (xHCI with standard debug) or `PNP0D15` (without), `_CRS`; inbox USBXHCI binds if the hardware is spec compliant [verified: Microsoft Learn, as quoted in usb-route 4.1]. Open: whether the DWC3 has the debug capability (decides `PNP0D10` vs `PNP0D15`), `_CCA`, what Windows does with `_DMA`/IORT for an xHCI (no Microsoft page found [verified: usb-route 4.4]).

## Decision (proposed)
1. **A separate SSDT, installed conditionally** by `WatariUsbSsdtDxe` at `EndOfDxe`, only if `gWatariUsbHostReadyProtocolGuid` reports `EFI_SUCCESS`. The DSDT v0 stays unchanged (no edit of an existing module). Precedent: the RAM-disk driver installs an NVDIMM SSDT conditionally [verified: R: `edk2-apple/WatariM1Pkg/README.md` T21].
2. **Device `XHC0` under `\_SB`:**
   - `_HID`: a vendor string. A project-private ID (`"WTRI0001"`) is proposed [hypothesis: the prefix is not a registered ACPI vendor ID; collision risk judged negligible; recorded so a registered ID can replace it by editing one template line].
   - `_CID`: `PNP0D10` by default, switched to `PNP0D15` if the measured extended-capability walk finds no debug capability (the ready protocol carries `DebugCap`).
   - `_UID`: the controller index (0 or 1).
   - `_CRS`: one 64-bit memory range at `0x3_8228_0000` (ATC0), length **0x8000**, and one `Interrupt` resource, level, active high, GSIV **809**; the address is above 4 GB so a QWord memory descriptor is used [hypothesis: resource-template detail not re-read]. Both numbers are generated from the layer's table row; `tools/check-dsdt-usb.py` fails the build if they differ.
   - Root hub child with `_ADR 0`, and port children with `_UPC`/`_PLD` (internal/external, connector type) as Microsoft's hierarchy rules ask [verified: Microsoft Learn, m3b-usb 4]; ports are visible to Windows; the exact `_PLD` contents are an implementer task from the Microsoft page.
   - No `_PS0/_PS3`, no `_DSM`: Windows sees the device always on; D3cold is out of scope.
3. **`_CCA` is decided by measurement, not by research.** Linux's DT implies non-coherent for the DWC3, NTASP registers coherent with a hedging comment [verified: usb-route 1.2: they disagree, neither is a measurement]. The EDK2 coherency probe (TEST-STRATEGY 8) on the real M1 decides; the SSDT template takes `_CCA` from the node/protocol. Until measured, the SSDT is not installed at all. Both values stay possible without edits (a parameter).
4. **DMA description:** no IORT entry for the DART (Windows treats DMA addresses as physical) [hypothesis, usb-route 4.4]. If G4 shows a DMA-addressing failure, an IORT variant becomes a new ADR.
5. **Hand-over:** the controller is halted and quiet at ExitBootServices so Windows re-initialises it [verified: Microsoft interrupt-masking rule, m3b-usb 4].
6. **Bench check first:** an xHCI node at the real address on the bench Windows VM must show "USB xHCI Compliant Host Controller" started or the expected problem code on an unbacked address (TEST-STRATEGY U12); it proves enumeration only.

## Consequences
- If bring-up fails, Windows shows nothing new (the situation of today), not a dead device.
- `_HID` is a project-private string until a registered one exists.
- The debug requirement of Microsoft (one debug-capable port initialised before hand-off) is met only as a side effect, if the core implements the capability and the controller state survives the quiesce [hypothesis, m3b-usb 4]; not claimed.

## Alternatives
- **A static xHCI node in the DSDT:** simpler, but a failed bring-up leaves a broken device and DSDT edits touch an existing module.
- **`PNP0D15` always:** honest if the core has no debug capability, but loses the `PNP0D10` benefit if it has one; decided by measurement instead.
- **A vendor `_HID` equal to Apple's:** not ours to claim; rejected.
- **Describing the DART in the IORT:** large (Windows then expects an IOMMU driver that does not exist) [hypothesis]; rejected for the first run.
