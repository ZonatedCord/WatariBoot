<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): EDK2 `ConIn` for the internal keyboard: not needed for Setup, deferred; the test driver is its seed

- Date: 2026-12-14 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/watari-spi-kbd/`.
- **This ADR approves no hardware step.**

## Context
The EDK2 platform has no console input: "ConIn: none", BDS must never wait for a key, and Microsoft requires the Simple Text Input protocol on systems with a built-in keyboard, so this is recorded as an M3b blocker for a shipping firmware (RISKS R-E14) [verified: R: `docs/design/watari-edk2-m1/DESIGN.md:140`; `docs/design/watari-edk2-m1/RISKS.md:24`]. Our boot flow today is unattended: a fixed boot entry, no menu, so firmware never reads a key [hypothesis: the bench and the day procedures boot a fixed entry today; no document states a rule that firmware never reads a key]. Windows Setup reads the keyboard through its own HID stack, not through firmware.

## Decision (proposed)
1. **Not built for the Setup goal.** G4 needs the Windows driver only.
2. **The EDK2 test driver `WatariSpiKbdProbeDxe` is built anyway** (G1b-G3) as the proving ground; it uses the same libraries as the Windows driver.
3. **ConIn is a later, optional gate (G8):** `WatariSpiKbdConInDxe` would wrap the test driver's key path into `EFI_SIMPLE_TEXT_INPUT_PROTOCOL` (and the extended protocol if the boot manager asks), translating HID usages to `EFI_INPUT_KEY` with a table; it would quiesce at ExitBootServices like the test driver. It becomes necessary if (a) a firmware menu or shell is wanted on the M1 with the laptop keyboard, or (b) the platform is to meet Microsoft's requirement as written.
4. Marco decides when (Q-2).

## Consequences
- Two consumers of the libraries (Windows, EDK2) with no duplicated protocol code; ConIn costs about one driver on top of the test driver [hypothesis: 8 hours, TASKS K-22].
- Until G8, a firmware prompt cannot be answered from the laptop keyboard; the USB route (watari-usb) remains the way to get a firmware keyboard.

## Alternatives
| Option | Why not (now) |
|---|---|
| ConIn first, Windows later | doubles the work before the stated goal; firmware does not need a key today |
| A hypercall console input fed by the layer | puts keyboard code at EL2, against the project rule [verified: R: `CLAUDE.md`] |
