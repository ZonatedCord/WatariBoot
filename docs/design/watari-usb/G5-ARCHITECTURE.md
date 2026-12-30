<!-- SPDX-License-Identifier: MIT -->
# ARCHITECTURE G5: install target on a USB disk (watari-usb)

- Project: Watari Boot, subsystem `watari-usb`, gate G5 · Date: 2026-12-14 · Version: 0.1 · Status: draft
- Linked documents: [G5-PRD](G5-PRD.md) · [G5-RISKS](G5-RISKS.md) · [G5-TEST-STRATEGY](G5-TEST-STRATEGY.md) · [G5-TASKS](G5-TASKS.md) · base: [ARCHITECTURE](ARCHITECTURE.md)
- Marking: **[verified: source]** / **[hypothesis]**. `E:` = EDK2 `edk2-stable202608` sources on the data disk. This document also holds the design patterns (section 7) and the interfaces in the small (section 4).

## 1. Context and containers

```mermaid
flowchart LR
  subgraph bench["Bench (development Mac)"]
    img["usb-image: WinPE VM applies Windows to a disk image"]
    bt["bench boot from usb-storage / usb-uas"]
  end
  subgraph mac["Any Mac, Marco only"]
    wr["usb-write: image to the physical target"]
  end
  subgraph m1["M1 (j293)"]
    host["Host Mac: watari-load.py --gate G5 --repeat"] --> layer["Watari EL2: wel2.usb=dma"]
    layer --> fw["EDK2 usbboot flavour"]
    fw --> guard["disk guard"] --> win["Windows: usbxhci, usbhub3, usbstor or uaspstor"]
    fw --> disk[("target disk, one port")]
    win --> disk
    ssd[("internal NVMe: not mapped, no driver, no ACPI node")]
  end
  img --> bt
  img --> wr --> disk
```

## 2. What Windows needs, topic by topic

### 2.1 DART route for writes
- The route is **bypass**, set by `WatariDartDxe` on the enabled streams of both DARTs of the controller, before the xHCI runs. At G1 the lock bit was clear, bypass supported and **not** active (`TCR` 0x80080, translate on), on both controllers [verified: R: `docs/design/watari-dart/BRIEF.md` section 2]. So a write to `TCR` is required.
- Reads and writes of the disk use the same stream setting: bypass is per stream, not per direction [verified: R: `re/usb-route.md` 2.1, TCR bits]. A disk write is a DMA **read** of RAM; a disk read is a DMA **write** of RAM. What differs between the two is the coherency failure (2.2), not the DART.
- Which of the two streams carries the xHCI traffic is not known [hypothesis]; both are set.
- Width: all guest RAM is above 4 GiB, so bypass must carry 36 bits and the controller must report `AC64 = 1` (ledger HF-32, USB-C, USB-E; unmeasured). EDK2 has the same need: without the 64-bit attribute its non-discoverable PCI layer must allocate below 4 GiB, which fails on a machine with no such RAM [verified: E: `NonDiscoverablePciDeviceIo.c` lines 750-775 and 901-905; `XhciDxe/Xhci.c` lines 2063-2071].
- Nothing restores the DART after `ExitBootServices`: the guest has no DART driver, and the layer does not touch it [hypothesis: the setting therefore persists for all of Windows' life].
- **The dedicated DART driver is not a prerequisite of G5.** Constraint for its design session: the installed Windows programs physical addresses above 4 GiB and knows no IOMMU. A translating DART has a 32-bit input [verified: R: `re/usb-route.md` 2.1], so a transparent replacement of bypass does not exist in a simple form; a translating design will probably change what Windows sees [hypothesis]. Say so in that session before promising US5-4.
- `ERROR` is unwatched after `ExitBootServices` (R-17). For hours of writes this is no longer acceptable as a silent gap: proposal (task U-42, Marco's decision) is a read-only periodic check in the layer that prints `USB DART ERROR code sid addr` on the panel. It reads two registers per DART and writes nothing.

### 2.2 DMA coherency
- Unknown, and the sources disagree: the Linux device tree marks no `dma-coherent` on the DWC3 [verified: R: `re/m3b-usb-display-windows.md` 2.4]; the earlier research records a different choice elsewhere and calls neither a measurement [verified: R: `re/usb-route.md` 1.2].
- Two separate failure shapes, both silent: (i) disk read: stale cache lines hide what DMA wrote; (ii) **disk write: dirty cache lines not yet in RAM, so the controller writes old data to the medium.** The probe of `TEST-STRATEGY.md` section 8 covers only (i). G5 adds (ii): fill a buffer with a new pattern without cache maintenance, write it to the disk, verify on a Mac.
- The result fixes `watari,dma-type` for EDK2 and `_CCA` for Windows. It is valid only for the DART mode in which it was measured (bypass); a new DART route means measuring again [hypothesis].
- `_CCA` is mandatory on Arm in practice (Linux treats it so [verified: https://docs.kernel.org/arch/arm64/acpi_object_usage.html]); what Windows ARM64 does with `_CCA 0` for USBXHCI was not found in any Microsoft page [hypothesis]. The bench cannot test it (no cache model).

### 2.3 SSDT: `_CCA`, `_HID`/`_CID` (Q-3, Q-4)
- The template has two open tokens: `@@CID_Q3@@`, which is the `_HID` since F-60 (the private `_HID "WTRI0001"` is gone), and `@@CCA_Q4@@` [verified: R: `edk2-apple/WatariM1Pkg/AcpiTables/WatariUsbSsdt.asl.template`].
- G5 does not choose them. It adds a rule: a G5 build takes both as **explicit build inputs** and fails without them; G5b may start only when both come from measurement (M4 debug capability walk; coherency probe). The bench uses `PNP0D10` and `_CCA 1`, labelled bench-only.
- New for boot: a wrong `_CCA` now damages a file system, not one test file. A wrong choice between `PNP0D10` and `PNP0D15` in `_HID` only changes the debug-capability claim [hypothesis].
- Root-hub ports are not described yet (`_UPC`/`_PLD`). If Windows treats the disk differently because the port is undescribed (removable, ejectable), add them; the bench cannot fully tell [hypothesis].
- The install needs no `_DMA` and no IORT entry [hypothesis, unchanged from ADR xhci-node decision 4].

### 2.4 Inbox drivers
| Driver | Needed for | Facts |
|---|---|---|
| `usbxhci` + `ucx01000` | the controller | binds by `_HID PNP0D10` [verified: M1-like bench, F-60]; binding to the **real** core is unproven |
| `usbhub3` | the root hub | inbox |
| `usbstor` | BOT sticks and enclosures, all speeds [verified: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-faq--introductory-level] | |
| `uaspstor` | UAS devices; the same page says it also loads for high-speed devices (software streams) and falls back to BOT when a device or controller has known problems [verified: same page] | so a UAS SSD on our USB 2.0 port likely uses it |

- Both storage drivers must be **boot-start** in the installed system, as must the xHCI chain. A normally installed Windows moved to USB often stops with `INACCESSIBLE_BOOT_DEVICE`; community reports fix it through `BootDriverFlags` under `HKLM\SYSTEM\HardwareConfig` or the `PortableOperatingSystem` value, and disagree on which [hypothesis: third party, for example http://blog.zorinaq.com/boot-win10-over-usb/]. **The bench decides** (task U-30): boot the image from USB with no tweak first, then add tweaks one at a time and keep the smallest set that works. The bench xHCI is PCIe and ours is ACPI, so the hardware may still differ [hypothesis].
- EDK2 has no UAS driver: its mass-storage code is BOT and CBI only [verified: E: `MdeModulePkg/Bus/Usb/UsbMassStorageDxe/` file list]. UAS devices expose BOT as alternate setting 0 [hypothesis], so the firmware uses BOT and Windows may switch to UAS. G5a and the first G5b use a **BOT-only stick or enclosure** to remove one variable.

### 2.5 USB power, role, and the DWC3 init
| Item | Who does it | State |
|---|---|---|
| PMGR power domains | iBoot/m1n1; never written by us | verified on as measured at G1 [verified: R: BRIEF, sessions 2026-12-11] |
| Core reset (`DCTL.CSFTRST`), `GCTL` host role, `SUSPHY` | **firmware** (`WatariDwc3HostDxe`) | implemented, bench only [verified: R: `re/dwc3-m1-step4-facts.md`, `docs/STATUS.md`] |
| USB2 PHY host mode, reset line, VBUS, CC orientation | nobody | [hypothesis: not needed for one USB 2.0 device attached before boot; decided by G2 (`PORTSC`)] |
| `USBCMD.R/S`, rings, port reset, enumeration | EDK2 `XhciDxe` in the boot flavour, then Windows | |
| Halt at `ExitBootServices` | `XhciDxe` halts the controller and does **not** reset it [verified: E: `XhciDxe/Xhci.c` lines 1917-1945]; Windows resets it when it takes over [hypothesis] |

- Windows never does DWC3 glue: it sees only the first 0x8000 bytes through `_CRS` [verified: R: `ARCHITECTURE.md` 5.3]. So everything Windows cannot redo must survive: host role, PHY state, DART bypass.
- Consequence: a controller reset by Windows that dropped the port role would be fatal. An xHCI reset (`HCRST`) is expected to leave the DWC3 globals alone [hypothesis; G4 tests it first, read-only].
- The disk draws power from the port with no PD driver, so no current is negotiated by us [hypothesis]. Use a stick or a low-power or self-powered SSD.
- No suspend: the answer file sets disk, sleep and USB selective suspend timeouts to never and turns hibernation and fast startup off. A disconnect of the boot disk is a bugcheck with no recovery.

### 2.6 How the installation is made
Decision in [ADR install-method](../../adr/draft-usb-install-method.md): **apply the image off target, on the bench**, then write it to the disk on a Mac. The M1 only boots and runs it.

Steps of `usb-image` (inside a WinPE VM on the bench, against a blank disk image):
1. GPT with fixed GUIDs: ESP (FAT32, 300 MiB or more), MSR, NTFS Windows partition; Windows requires GPT and an ESP [verified: MS UEFI page, "Installation requirements"].
2. `Dism /Apply-Image` of `install.wim` [verified: https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/capture-and-apply-windows-using-a-single-wim], then `bcdboot W:\Windows /s S: /f UEFI`. The `/s` and `/f UEFI` options are documented on the BCDBoot options page: with `/s` no NVRAM entry is written and the firmware's default path on the ESP is relied on; `/f` needs `/s` [verified: https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/bcdboot-command-line-options-techref-di].
3. Offline settings in the applied image: boot-start USB drivers (2.4), no hibernation, no sleep, BitLocker device encryption off.
4. Answer file: skips OOBE, creates a local account, autologon once. Without it first boot waits for a keyboard we do not have.
5. Later, when it exists, the internal keyboard driver is added offline (`watari-spi-kbd`).
6. Tag partition: a 1 MiB partition of the Watari tag type, holding the tag line in its first sector (4.2). It is read raw, so the check needs no file-system driver.

The second route (G5c) runs the same script from WinPE on the M1. It needs the RAM disk and USB together, and an `install.wim` source on the one disk (there is no second port).

### 2.7 Boot path
What the firmware must do so that Setup or WinPE **sees** the disk: DART bypass (for DMA), DWC3 in host mode, controller halted, SSDT installed. Windows itself needs no EDK2 USB stack for that, but the SSDT is installed only after the disk guard approved (4.1), and the guard needs the stack. So **every firmware that installs the SSDT contains the stack and the guard**, including the G4 configuration of the base design.

What it must do so that the machine **boots from** the disk: all of the above, plus `XhciDxe`, `UsbBusDxe` and the guarded mass-storage driver over a non-discoverable xHCI, then the existing `PartitionDxe` and `Fat` [verified: R: `WatariM1Pkg.fdf`], then the boot manager's existing search for `\EFI\Microsoft\Boot\bootmgfw.efi` [verified: R: `WatariM1BootManagerLib` header]. `winload` reads the kernel and boot drivers through the firmware's Block I/O, so a RAM-disk copy of the boot manager alone would not be enough [hypothesis].

```mermaid
sequenceDiagram
  participant H as Host loader
  participant L as Layer
  participant F as EDK2 usbboot
  participant W as Windows
  H->>L: payload, wel2.usb=dma gate G5, no ramdisk
  L->>F: FDT node, DWC3 and DART windows
  F->>F: DART verdict, bypass, DWC3 host, XhciDxe
  F->>F: mass-storage driver classifies from raw reads, writes blocked
  F->>F: exactly one tagged disk, then writes allowed
  F->>F: install SSDT, then start bootmgfw from the target ESP
  F->>W: ExitBootServices (xHCI halted)
  W->>W: usbxhci starts, boot disk mounts
  W->>L: restart = PSCI SYSTEM_RESET
  L->>H: watchdog reset, proxy returns
  H->>L: same payload again (bounded repeat)
```

Restart facts. Windows variables are lost at each reset (RAM-backed), so the boot order comes from the firmware's file search, not from `BootOrder`. `bcdboot` GUID references survive because the image is copied raw [hypothesis]. Whether VBUS and the disk come back after a watchdog reset without a PD driver is **unknown** [hypothesis] and is checked first in G5b. For the first G5b run use `wel2.hold=1`, so a restart stops with the panel readable instead of resetting.

### 2.8 The internal disk is not a target
| Layer of defence | Fact |
|---|---|
| CPU access | the M1 guest stage 2 is RAM only, plus the explicitly added windows [verified: R: `el2/boot/main.c` lines 465-467]; no ANS or SART window exists |
| Firmware | no driver for ANS in `WatariM1Pkg` [verified: R: `WatariM1Pkg.fdf`] |
| Windows | no inbox driver binds ANS, and no ACPI or PCI node describes it [verified: R: `docs/design/install-target/OPTIONS.md` 2; hypothesis for "nothing else would bind"] |
| m1n1 | stops NVMe before hand-over [verified: R: `docs/design/watari-el2-m1boot/DESIGN.md` line 52] |
| DMA | bypass reaches all physical addresses the controller is told to use; reaching the NVMe controller's registers by a stray DMA is not excluded, turning that into a disk write would need a valid queue set-up and is considered not credible [hypothesis] |
| Test | a host test asserts that no layer window overlaps the ADT ranges of `ans`/`sart` (fixture ADT), part of task U-35 |

## 3. Modules

| Module | Single responsibility | Interface | Depends on |
|---|---|---|---|
| `usb-image` (`tools/usb-install/`, bench) | Build a bootable Windows disk image | `make-image.sh <iso> <out.img>` plus manifest | existing bench VM tooling |
| `usb-write` (`tools/usb-install/`, Mac) | Copy an image onto one approved physical disk | `write-image.py <img> <disk>` (dry run by default) | tag format |
| `WatariUsbDiskGuardLib` | Classify one disk from raw block reads | pure `WatariDiskClassify()` plus a read-only collector | `WatariUsbPlatformLib` |
| `WatariUsbMassStorageDxe` (project copy of EDK2 `UsbMassStorageDxe`, BSD-2-Clause-Patent) | Expose Block I/O only for a disk the library approved, with writes refused until the final decision | `EFI_BLOCK_IO_PROTOCOL` | guard library, `UsbIo` |
| `WatariUsbDiskGuardDxe` | Take the final decision: exactly one approved disk | protocol `gWatariUsbDiskApprovedProtocolGuid` | mass-storage driver |
| `WatariUsbSsdtDxe` (designed) | Install the xHCI SSDT | build inputs `CID`, `CCA` | ready protocol; **approval protocol, always** |
| `WatariM1BootManagerLib` (existing, changed) | Choose the boot source | RAM disk if present, else approved USB | approval protocol |
| `usb-windows` (existing, changed) | Accept the G5 gate token | `wel2.usb.gate=G5` with `dma` | G3 code |
| `watari-load.py` (existing, changed) | Send the payload, repeatably | `--gate G5 --repeat N` | proxy |
| `WatariUsbWriteTest` (test build) | Prove the write path without Windows | seeded pattern inside the scratch partition | approval protocol |

Not modules: the `--usbboot` DSC/FDF flavour and its build checks.

Dependency graph (acyclic): `bootmgr -> guard dxe`; `ssdt -> guard dxe`, `ssdt -> dwc3`; `guard dxe -> mass storage -> guard lib -> platform lib`; `dwc3 -> dart`; host tools depend only on the tag format. The stock `UsbMassStorageDxe` is forbidden by a build check in every flavour.

Changes to existing modules, and why they cannot be avoided: the boot manager gains a source policy (two bootable sources can now exist); the layer and loader gain one gate value (gates are closed lists on purpose).

## 4. Interfaces in the small

### 4.1 Disk guard: classify before anything can write
Why the guard cannot sit above the disk drivers: EDK2 `PartitionDxe` **writes** to a disk when it connects to a damaged GPT: it restores the primary table from the backup, or the backup from the primary [verified: E: `MdeModulePkg/Universal/Disk/PartitionDxe/Gpt.c` lines 146-185, calls to `PartitionRestoreGptTable`]. `UsbBusDxe` connects new devices recursively [hypothesis: from the EDK2 source, not re-read], so a guard that runs "later" runs too late.

So the check is inside the mass-storage driver, **before Block I/O is installed**:
1. Its `DriverBindingStart` reads the disk with raw USB read commands only: protective MBR, primary GPT header and entries, the backup at the primary's `AlternateLBA`, the tag sector.
2. `WatariDiskClassify` decides. Any verdict but approved: **no Block I/O is installed**, so no disk, partition or file-system driver can bind.
3. An approved disk gets Block I/O whose `WriteBlocks` and `WriteBlocksEx` return `EFI_WRITE_PROTECTED` until the final decision below. Both GPT copies are already valid, so `PartitionDxe` has nothing to repair.
4. Final decision, by `WatariUsbDiskGuardDxe` before the SSDT and the boot: the xHCI is connected, the root ports are stable for a settle time (value from the bench, [hypothesis: 5 s or more]), and there is **exactly one USB device, a mass-storage device with exactly one unit, approved**. The RAM disk is not a USB device and is not counted. Zero, two or more, a hub, a unit with another verdict, or a device that appears after the decision: no SSDT, writes stay refused, no boot, one panel line `USB: disk REFUSED (<reason>)`, halt. There is no override.
4a. **Write rule (U-32b review):** the unit gate re-reads LBA 1 (disk GUID) and checks size and block size before every write and revokes the approval on any difference. Firmware-side writes after approval (the U-38 write test) must therefore never touch GPT LBA 1 or the last LBA; there is no exemption.
5. After `ExitBootServices` nothing checks a newly plugged device: hot-plug stays forbidden by the gate rules.

```c
typedef enum {
  DiskApproved,       /* both GPT copies valid and equal, every type allowed, one valid tag partition */
  DiskForeign,        /* any partition type outside the allow-list */
  DiskUntagged,       /* no tag partition, two of them, or a tag naming another disk GUID */
  DiskUnreadable      /* no protective MBR, hybrid MBR, a GPT copy missing, damaged or different, read error */
} WATARI_DISK_VERDICT;

WATARI_DISK_VERDICT WatariDiskClassify (IN CONST WATARI_GPT_VIEW *Gpt, IN CONST UINT8 *TagSector, IN UINTN Len);
```
Pre: `Gpt` was filled from raw reads, or is marked invalid. Post: no I/O, no allocation, no write. Rule order: unreadable, foreign, untagged, approved; **foreign wins over a valid tag**.

Allowed partition type GUIDs; every other type is refused (the four Windows values are [hypothesis: written from memory, check against the Microsoft page before coding]):

| Type | GUID |
|---|---|
| EFI system partition | `C12A7328-F81F-11D2-BA4B-00A0C93EC93B` |
| Microsoft reserved | `E3C9E316-0B5C-4DB8-817D-F92DF00215AE` |
| Basic data | `EBD0A0A2-B9E5-4433-87C0-68B6B72699C7` |
| Windows recovery | `DE94BBA4-06D1-4D40-A16A-BFD50179D6AC` |
| Watari tag (project value) | `68650C03-FE92-409A-99EE-5EEE56C908F3` |
| Watari scratch (project value) | `4F33E938-A457-40F9-B699-AC58587BF364` |

Apple types (APFS, HFS+, Core Storage, Apple boot) are therefore refused. That collides with the install target recorded on issue #103 (a 128 GB partition of Arthur, which keeps APFS partitions); whether the rule stays is question Q5-2, and until it is answered the refusal stands.

### 4.2 Tag partition
One partition of the Watari tag type, 1 MiB. First sector, ASCII, then zeros: `WATARI-TARGET 1 <GPT disk GUID>`. Written by the image builders, checked by `usb-write` and by the guard. It guards against mistakes, not against an attacker.

The **scratch partition** (Watari scratch type, name `WATARI-SCRATCH`) has no file system. The write test may write only inside the LBA range of its GPT entry. The G3/G5a scratch image (`tools/usb-install/make-scratch-image.py`, U-45) holds a tag partition, a basic-data partition filled with a seeded pattern (for the G3 raw reads) and a scratch partition of at least 1.5 GiB.

**Order in the G3/G5a image (U-45):** the data partition comes first and starts at LBA 2048, then the tag partition, then the scratch partition. The G3 reader probes LBA 2048 for a block of `0x55` (`PATTERN_LBA` in `edk2-apple/WatariM1Pkg/Drivers/WatariUsbRoReadDxe/WatariUsbRoReadDxe.c`) [verified: that file, line 60], so the first partition must start there. The tag is found **by its type GUID, not by position**: the guard must not depend on partition order. The image's bytes differ from the bench stick of `tools/m1bench/usb-g3-stick.py`: there the stream starts at byte 0 and block 0 is not a real MBR; here block 0 is a protective MBR and the pattern stream starts at LBA 2048 [verified: both tools]. Hashes of the two are therefore not comparable.

### 4.3 `usb-write` refusal rules
The image is first copied to the **internal storage of the writing Mac**, and the data disk "Arthur Fonzarelli" is ejected before writing; otherwise the one-external-disk rule below refuses (images are built on Arthur). The copy is deleted afterwards and never enters the repository.

A disk is accepted only if it is **blank** (no partition table or file system: first and last MiB all zero) or carries a valid Watari tag. **Any other non-blank disk is refused, with no override**, whatever it holds (NTFS, exFAT, Linux, APFS). Blanking a new or old disk is a separate manual act by Marco, outside this tool.

"Blank" is a weak test: a disk whose partition table was wiped, or whose first and last MiB were zeroed, is accepted although its data may be recoverable. The typed confirmation must say so for a blank disk: "no partition table found; only the first and last MiB were checked; any data further on may be recoverable and will be destroyed".

Also refused: an internal or synthesized disk; any Apple partition or APFS container, tag or not; a system or Time Machine volume; a disk smaller than the image; more than one external disk attached; an interactive confirmation (size and model typed back) that does not match. Default is a dry run that prints the plan. Agents never run it against a physical disk.

### 4.4 Errors and naming
Same closed `EFI_STATUS` set and `USB: <module> <step> <ok|FAIL reason>` lines as `DESIGN-IN-THE-SMALL.md` section 1. Host tools exit 0 done, 1 refused, 2 usage.

## 5. Data flow and boundaries
`install.wim` to image (bench) to a copy on the writing Mac to disk to RAM by DMA (M1). The only contract between bench, Mac and firmware is the disk itself: GPT plus tag partition. Between firmware and Windows: ACPI (SSDT) and hardware state left behind (host role, DART bypass, halted xHCI). The loader is the only check that a G5 run uses the guarded firmware: it refuses `--gate G5` unless the payload manifest says `usbboot=1`; the layer cannot verify that.

## 6. Extension points
| To add | How |
|---|---|
| A new allowed type or refusal reason | one row in the classifier table |
| Internal keyboard driver in the image | one step in `make-image.sh` |
| UAS in firmware | a new EDK2 driver beside `UsbMassStorageDxe`; nothing else changes |
| Dedicated DART driver | `watari,route` and `WatariDartDxe` branch already exist; the image is rebuilt only if Windows must see a different DMA description |
| Standalone boot (no host) | a new payload step in m1n1 stage 2; separate gate and design |

## 7. Design patterns
| Module | Pattern | Why | Rejected | Cost |
|---|---|---|---|---|
| disk guard | pure decision core + type allow-list, placed below Block I/O | testable without hardware; no driver can bind a refused disk | a guard after the disk drivers (`PartitionDxe` may already have written) | a project copy of the EDK2 mass-storage driver to maintain |
| SSDT install | precondition chain through protocols | a failed step leaves Windows without USB, never with a half-ready one | static DSDT node | one more protocol |
| build | flavour with negative build tests | production stays free of the stock stack | runtime switch in one image | one more artifact to hash |
| image | declarative recipe with manifest | reproducible inputs | hand-run DISM session | script upkeep |
| gates | closed token list, fail closed | accidents cannot reach a write mode | a boolean "enable writes" | edit per new gate |
