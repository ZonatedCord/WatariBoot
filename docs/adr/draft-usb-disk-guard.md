<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Only a tagged disk with allowed partition types is ever written

- Date: 2026-12-14 · Status: **proposed**. Number assigned at merge. Design: `docs/design/watari-usb/G5-ARCHITECTURE.md` 2.8 and 4.

## Context
G5 is the first gate where Windows writes to a disk. The likely accidents are a wrong disk on a Mac when the image is written, and a data disk plugged into the M1. Two facts make "check later" unsafe: EDK2 `PartitionDxe` writes to a disk with a damaged GPT as soon as it connects [verified: EDK2 `PartitionDxe/Gpt.c` lines 146-185], and Windows may offer to initialise what it cannot read. The internal NVMe is already unreachable: not mapped by stage 2, no driver, no ACPI node.

Issue #103 records the plan agreed with Marco on 2026-12-11: the install target is a 128 GB partition of Arthur, never the whole disk, and the "never Arthur on the M1" rule of 2026-11-24 is lifted only after the NAS backups are done and checked and Marco has shrunk the APFS container himself.

## Decision (proposed)
1. The target carries a tag partition that names its GPT disk GUID; only listed partition types are allowed (G5-ARCHITECTURE 4.1).
2. The firmware classifies a disk from raw reads before Block I/O exists for it, and refuses every write until the final decision. No flavour carries the stock mass-storage driver.
3. Approval needs exactly one USB disk. No approval means: no SSDT (in every flavour), no boot, a panel line, halt. No override option exists.
4. The host writer accepts only a blank or a tagged disk, never one with Apple partitions, with no override.
5. **Points 1 and 4 for Apple partitions are pending Marco's answer to Q5-2**, because they refuse the target recorded on issue #103. Until then they apply, and no Arthur connection is made under this design.

## Consequences
- With this rule Arthur cannot be used: the partition of issue #103 sits beside APFS partitions. Keeping that plan needs a weaker rule, and a weaker rule cannot confine Windows to one partition: the guard approves a whole disk. The recommendation is a dedicated disk.
- A new disk must be blanked by hand before it can be written. "Blank" only checks the first and last MiB, so a wiped-table disk with recoverable data is accepted; the typed confirmation says so.
- The project maintains a copy of the EDK2 mass-storage driver.
- The guard stops mistakes, not an attacker; a device plugged in after `ExitBootServices` is not checked.

## Alternatives
- **Procedure only:** one wrong cable costs the backups.
- **Guard above the disk drivers:** too late, the partition driver may already have written.
- **Refuse by size or serial list:** depends on someone keeping the list right.
- **Guard inside the layer:** puts a USB stack at EL2; rejected by the architecture rule.
