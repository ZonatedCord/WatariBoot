<!-- SPDX-License-Identifier: MIT -->
# DESIGN-STATUS: the M1-like QEMU bench

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Version: 0.2 · Status: reviewed (independently reviewed 2026-11-29, two rounds; approved by Marco: option A, GPL island, independence rules, part 3 on night 4, cut order, rebuild windows)
- Documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) (analysis) · [HARDWARE-FACTS](HARDWARE-FACTS.md) (fact ledger) · [TASKS](TASKS.md)
- ADRs (drafts): `docs/adr/draft-m1-bench-qemu-model.md` (ADR-0001: approach and stack) · `docs/adr/draft-m1-bench-independence.md` · `docs/adr/draft-m1-bench-qemu-patch-licence.md` · `docs/adr/draft-m1-bench-dart-model.md`

## Phases
- [x] 1. Discovery: done (repo read: `tools/qemu-watari`, `plat_m1`, `re/` notes, results of 2026-11-13; `ls`/`which` of the data disk and tools; not greenfield)
- [x] 2. Analysis: done (RISKS.md; ledger HARDWARE-FACTS.md)
- [x] 3. Stack recommendation: done (ADR `draft-m1-bench-qemu-model`: 4 options, A chosen)
- [x] 4. Architecture: done (ARCHITECTURE.md, C4 x3, traceability)
- [x] 5. Design patterns: done (DESIGN-PATTERNS.md)
- [x] 6. Design-in-the-small: done (DESIGN-IN-THE-SMALL.md)
- [x] 7. Test strategy: done (TEST-STRATEGY.md)
- [x] 8. PRD assembly: done (PRD.md)
- [x] 9. Self-review: done with reservations (below)
- [x] 10. Report: done (returned to the caller)

## Quality gate
- Maintainability: pass (single responsibility per module in ARCHITECTURE 4; error conventions in DESIGN-IN-THE-SMALL 1; one concern per patch)
- Reproducibility: pass (TEST-STRATEGY 8: pinned QEMU, DTB from DTS, icount, printed command line, one lock; no "depends on the machine")
- Modularity: pass (acyclic graph in ARCHITECTURE 4; model and layer never see each other; interfaces are options, registers, log lines)
- Extensibility: pass (ARCHITECTURE 8: new register, source, variant, SoC without editing existing modules, or the exception is stated)

## Mechanical checks (self-review)
- No unresolved placeholder markers in the new documents (checked by grep).
- FR/NFR traceability: ARCHITECTURE 4 table maps every FR-1..FR-14 and NFR-1..NFR-9 to modules.
- Cross-document consistency: patch numbers 0004-0011, module names `wm1-*`, check ids B1-B12, ledger ids HF-01..HF-39 are the same in all documents; the earlier idea of a guest-visible debug page was removed everywhere (DESIGN-IN-THE-SMALL 2.4, ARCHITECTURE 6).
- Reservations: (1) QEMU 11.1.2 internals were **not read** in this session (the build tree is not attached, reading it was out of scope for a design-only run); all such points are marked [hypothesis] and are the first task of each part ("source read"). (2) Efforts are hypotheses. (3) The licence reading of "mere aggregation" is not legal advice.
- Independent verification: done 2026-11-29 (two rounds, defects fixed in a30d08f and the following commit); Marco approved the five decisions.

## Blocking questions
- (none) Decisions for Marco are listed in PRD 9; none blocks starting part 1 once he approves the approach.

## Non-blocking questions
- Q-B1..Q-B6 in RISKS section 6.
