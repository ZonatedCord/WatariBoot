<!-- SPDX-License-Identifier: MIT -->
# Frequently asked questions

Short, honest answers for people arriving from a post. Each answer points to the document that backs it. Current state: [STATUS.md](STATUS.md).

## 1. What is Watari Boot?

An open research project to run **Windows 11 ARM64 natively on Apple Silicon**, chosen at power-on, with **no macOS underneath** and no virtual machine such as Parallels or UTM. The first target is the 13" M1 MacBook Pro (t8103, j293). Windows on Arm expects a standard Arm platform (a GIC interrupt controller, PSCI, ACPI), while Apple Silicon has its own interrupt controller (AIC) and delivers its timer as FIQ. Our experiments indicate (V2, F-14) that Windows needs a real GIC, so the project adds a **minimal EL2 layer** ("Watari EL2") below Windows: a virtual GICv3, PSCI, the timer FIQ turned into a normal interrupt, and IPIs. Everything else (cores, memory, peripherals) stays native. See the [README](../README.md), [adr/draft-plan-b-el2-layer.md](adr/draft-plan-b-el2-layer.md) and [design/watari-el2/](design/watari-el2/).

## 2. Can I install it today?

**No.** What works now:
- In **QEMU** (on a Mac, nothing touches your disk or boot setup), Windows 11 ARM64 boots on top of our layer to the lock screen.
- On a **real M1**, **Windows Setup starts from a USB stick** on top of the layer, and Windows reads that stick (2026-12-30). The internal keyboard does not type in Windows there yet; the fix works on our QEMU bench, where the trackpad also works as a simple mouse. It needs a second machine as a tethered debug host, our layer and firmware run from RAM, and there is no driver for the internal SSD, so nothing can be installed.

Sources: milestone table in the [README](../README.md), [STATUS.md](STATUS.md).

## 3. When will it be usable?

There is no date. The next milestone is **M3b**: Windows on the real M1 to the lock screen, with the built-in display and a keyboard ([PLAN.md](PLAN.md), M3b row). Windows already reads a USB stick on the real M1; a keyboard that types in Windows is the next gap, then a place to install Windows. The README estimates a usable Windows on a real M1 (desktop, storage, keyboard, USB) at "months, not weeks".

## 4. Which Macs?

The first target is the **13" M1 MacBook Pro** (t8103, j293). Other Apple Silicon Macs come later: [PLAN.md](PLAN.md) lists "all Apple Silicon" as the last phase and notes that M1 Pro/Max and M2+ need support for the second-generation interrupt controller (AICv2). Nothing else is supported or tested today.

## 5. Can it damage my Mac?

The real-hardware runs themselves load everything into RAM, tethered to a second Mac, and write nothing to the M1's disk. One earlier step did change the test Mac's disk: on 2026-11-10 the Asahi installer shrank the macOS container (245 GB to 230 GB) and created a small "Tethered boot (m1n1)" stub plus about 12.6 GB of unpartitioned space for m1n1, after an APFS repair (`fsck_apfs -y`) of pre-existing corruption on the macOS Data volume that blocked the resize ([F-29](FAILURES.md), [session diary](sessions/2026-11-10-ciani-01.md)). System Recovery was left untouched and macOS stayed the default boot OS, but macOS's container was resized and repaired, so "never touched" would be wrong. Later forced power-offs once showed the Startup Recovery assistant; nothing was reinstalled and nothing of ours writes the disk, NVRAM or boot policy [hypothesis: the power-offs caused it] ([FAILURES.md](FAILURES.md)). Any future install would go only through the Asahi installer, after a backup. That said, this is experimental boot code: **never run it on a machine you cannot afford to restore, and always back up first.** The bench in QEMU does not touch your Mac's disk or boot configuration.

## 6. Can I try something today?

- Host tests, no Windows needed: `make -C tools/acpigen test` (ACPI table generator) and `make -C el2 test` (the layer's vGIC model).
- The **QEMU bench**: an Apple Silicon Mac, Homebrew, plenty of disk (we keep 75-115 GB of data on an external disk) and your own official Windows 11 ARM64 ISO. Steps: [README, "Try the QEMU bench"](../README.md). Everything the project installs is listed in [INSTALLED.md](INSTALLED.md) and removable with `tools/uninstall-watari.sh`.
- **Real hardware** needs an M1 Mac, a second machine as debug host (a Mac or an Arduino UNO Q), and a backup. The step-by-step procedures are in [procedures/](procedures/), listed in order in their [index](procedures/README.md). The latest is [m3a-day8.md](procedures/m3a-day8.md); each run needs its own approval on the day. Please do not improvise on a Mac you care about.

## 7. Does it contain Microsoft code? What about licenses?

No Microsoft code or binaries, and we do not analyse or disassemble Microsoft software; you need your own legitimate copy of Windows ([ADR-0005](adr/0005-no-microsoft-binaries-in-repo.md), [README, Legal](../README.md)). Our code is written from specifications: we do not copy code from KVM (GPL-2.0), m1n1 or NTASP ([adr/draft-el2-license.md](adr/draft-el2-license.md)). The repository is under the [MIT License](../LICENSE); files with another `SPDX-License-Identifier` (for example the EDK2 drivers, `BSD-2-Clause-Patent`) follow that license. The project is not affiliated with, endorsed by, or sponsored by Apple, Microsoft, Arm, or the Asahi Linux project.

## 8. How is it related to Asahi Linux and m1n1?

Independent project, not affiliated with Asahi Linux. We rely on their public work: **m1n1**, the Asahi bootloader, loads our layer and provides the USB proxy used on hardware days (see the diagram in the [README](../README.md)), and the Asahi documentation helps us understand the hardware. Credits, with what each project taught us: [CREDITS.md](../CREDITS.md).

## 9. Is it built with AI? What is the cost counter?

Yes. Marco and Flavio build it with AI agents doing much of the research and implementation (Claude Code: Haiku agents scan (read-only), Sonnet agents write and review, Opus plans and verifies, long tasks run in autonomous "Ralph" loops). Every technical claim in the docs is marked verified (with a source) or hypothesis. The README publishes the estimated pay-as-you-go cost of this work, per model, for transparency; it is computed from local Claude Code transcripts by `tools/token-usage.py` (see the README's "How this is built" and "Tokens and costs"). Failed attempts are documented too: [FAILURES.md](FAILURES.md).

## 10. How can I help?

Most useful right now, from the current phase ([STATUS.md](STATUS.md)): the **internal keyboard and trackpad in Windows** ([F-61 to F-63](FAILURES.md), [#126](https://github.com/ZonatedCord/WatariBoot/issues/126)), then a dedicated **DART/IOMMU** driver and the **internal SSD** ([#48](https://github.com/ZonatedCord/WatariBoot/issues/48)), and the **EL2 layer** itself. Design: [design/watari-usb/](design/watari-usb/), [design/watari-el2/](design/watari-el2/). Also welcome: reading and challenging our "hypothesis" claims, and sharing dead ends in [FAILURES.md](FAILURES.md).

- Read [CONTRIBUTING.md](CONTRIBUTING.md) before your first pull request.
- Bug reports and hardware reports: the issue forms in `.github/ISSUE_TEMPLATE/` (including a form for results from a real Mac).
- Security problems: do not open a public issue; follow [SECURITY.md](../SECURITY.md).
