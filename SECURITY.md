<!-- SPDX-License-Identifier: MIT -->
# Security policy

Watari Boot is a research project. It is not usable as a product and has no stable release.

## Supported versions

Only the `main` branch is supported. There are no releases and no backports.

## Scope

Please report problems in what this repository contains:

- **Watari EL2** (`el2/`): the layer runs below Windows with full control of the machine, so a bug there can break isolation, memory safety or boot integrity.
- **EDK2 firmware and drivers** (`edk2-apple/`): our platform code and ACPI tables.
- **Host tools** (`tools/`): in particular the scripts that talk to m1n1 over USB, which can write to a real Mac's memory.

## Out of scope

Bugs in third-party projects belong to them: m1n1, Asahi Linux, EDK2 upstream, QEMU, Windows itself. If our code merely triggers one of those bugs, tell us, but report it upstream too.

## How to report

Report privately through GitHub: on the repository page, Security tab, **Report a vulnerability** (private vulnerability reporting). Do not open a public issue for a vulnerability. We do not use email for reports.

Please include:

- what is affected (file, component, commit) and the impact you see;
- steps to reproduce, or a proof of concept;
- your environment (Mac model, m1n1 version, QEMU version, whichever applies).

Never attach serial numbers, photos that show serial numbers, or `prepared-fdt.dtb` files: they identify your machine. Remove personal data from logs first.

We will acknowledge a report as soon as we can; this is a small volunteer project, so there is no response-time guarantee.
