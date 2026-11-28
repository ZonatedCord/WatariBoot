<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Keeping the GPL-2.0 QEMU patches separate from the MIT code

- Date: 2026-11-28 · Status: **proposed**. The number is assigned at merge. Extends `tools/qemu-watari/README.md` "License".

## Context
QEMU is GPL-2.0-or-later (per file). A patch that adds files to QEMU or edits QEMU files is a derivative work of QEMU and must be
GPL-2.0-or-later. The layer (`el2/`), the guest checks and the tooling are MIT. `docs/adr/draft-el2-license.md` forbids copying
GPL code (KVM, m1n1) into the layer. The bench must not open a path for GPL code to flow into MIT files, or the other way.

## Decision (proposed)
1. **One GPL island**: everything that contains or modifies QEMU source lives under `tools/qemu-watari/patches/` and `tools/qemu-watari/build.sh`;
   every file carries `SPDX-License-Identifier: GPL-2.0-or-later`. New QEMU source files added by a patch carry the same tag and QEMU's usual header.
2. **MIT side**: `el2/` (layer, test guest, B-checks), **`tools/m1bench/`** (run script, report, fact checker, `park.S`, `variants.conf`), `docs/`. The MIT tooling lives **outside** `tools/qemu-watari/`, because that README declares every file of its directory GPL-2.0-or-later and mixing licences inside it would contradict it. `tools/qemu-watari/README.md` gets a one-line pointer to `tools/m1bench/` in task P1-0. These
   never include a QEMU header and never contain a line copied from QEMU or from any other emulator. They talk to QEMU only through its
   public interface: command-line options, guest-visible registers and MMIO, log lines. That is aggregation, not derivation.
   [hypothesis: the usual reading of the GPL FAQ on "mere aggregation"; not legal advice, Marco decides whether he wants a second opinion.]
3. **Data crossing the border**: ids, register encodings, addresses and field positions of the fact ledger are facts, not code. The patches cite
   `HF-nn` strings; no ledger text is pasted into a patch beyond the id and a short comment.
4. **Clean-room for the model**: written from the ledger and public documentation only (ADR `draft-m1-bench-independence`, rule 2). QEMU's own device models
   are read for the API, as `tools/qemu-watari/README.md` already says. Nothing from qemu-t8030, Inferno (AGPL), Asahi, m1n1 or KVM code. Reading a public document for a register layout is allowed; pasting code is not.
5. **Distribution**: the repo distributes patches and the build script, not a QEMU binary. If a binary is ever shared it ships with the
   source offer: tarball version plus the patch series (the "corresponding source").
6. **Upstreaming**: not planned. If wanted, the patches would be re-based on QEMU master and sent under QEMU's rules; nothing here prevents it.
7. **Mechanical check**: `tools/m1bench/check_licence.py` (task P1-0) fails when a file under `el2/` or `tools/m1bench/` contains `#include "qemu/` or
   `#include "hw/`, or when a file added by a patch lacks the GPL tag.

## Consequences
The licence boundary is a directory boundary plus one script. Cost low. Risk: someone copies a helper across; mitigated by the check and the review rule.

## Alternatives
- A QEMU "plugin" or external process in the MIT tree: QEMU has no stable out-of-tree interface for CPU system-register models [hypothesis]; rejected.
- Relicense everything GPL: contradicts the project's licence ADR.
