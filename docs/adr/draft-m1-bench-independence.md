<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): How the M1-like bench avoids confirming our own assumptions

- Date: 2026-11-28 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/m1-like-bench/`.

## Context
The bench is written by the same project that wrote `plat_m1`. If both encode the same wrong idea about the hardware, the bench
passes and tells us nothing (common-mode error). A bench cannot find wrong ideas about the hardware; it can find wrong code,
and it can **show which ideas the code depends on**. The decision is how to get the second benefit and avoid the false
comfort of the first.

## Decision (proposed): seven mechanisms, all mandatory
1. **Fact ledger** (`docs/design/m1-like-bench/HARDWARE-FACTS.md`): every modelled behaviour is a row with a grade `HW` (measured on our M1), `PUB`
   (public source read) or `ASM` (our assumption). The model cites row ids in code (`WM1_FACT("HF-nn")`); a checker fails on missing,
   unused or ungraded rows.
2. **Provenance rule**: the model is written from the ledger and the public sources it names. Its author does not read the consumers:
   `el2/vgic/apple_fiq.c`, `el2/vgic/vpmu_pmc0.c`, `el2/boot/plat_m1.c`, `el2/boot/catch.c`. In the agent workflow one Sonnet agent writes
   the model, another one (separate context) changes the layer; the independent verifier required by CLAUDE.md checks every hunk against its row.
   A row too thin to implement becomes a question, not a guess.
3. **Variants**: every `ASM` row and every disputed `PUB` row has at least one alternative behaviour in the model, chosen by a
   machine option. The bench runs the layer under the assumed behaviour and under each alternative. The expected outcome of an alternative
   is declared **before** the run (identical PASS, safe failure with a diagnostic, or "not claimed"); a hang or an undiagnosed halt is a layer bug.
4. **Mutation sensitivity**: a row is "live" if switching it to a variant changes at least one bench check. A row with
   no effect is reported (the bench does not test that assumption); the number of dependent checks is the row's sensitivity.
5. **Hardware golden vectors**: every `HW` row becomes a test of the **model alone** (a bare guest at EL2, no layer) that reads the
   measured values (ID registers, MPIDRs, AIC EVENT sequences). The model must reproduce what the M1 gave. This is the only
   oracle independent of both the layer and the model's author.
6. **Claim vocabulary**: bench results are written "bench-consistent" and carry the number of `WM1-HYP` lines the run used. No document may turn a bench
   PASS into [verified]. `docs/STATUS.md` wording follows this.
7. **Feedback to hardware**: the `ASM` rows sorted by sensitivity are the read-only measurement list of the next M1 day
   (RISKS 5). After the day, rows are re-graded and the model switched to the measured behaviour; a layer test that
   passed only under a now-refuted assumption is a finding to report.

## Consequences
- Extra cost: maintaining the ledger (39 rows now), writing variants, a mutation run (TEST-STRATEGY 5). About 15-20 % of the bench effort [hypothesis].
- The honest output of the bench is a **ranked list of hardware questions** plus a regression net for layer code; it is not "the layer works on the M1".
- Rules 2 and 6 are social, rules 1 and 5 are mechanical. Reviewers enforce 2 and 6.

## Alternatives
- *No process, trust the author*: rejected, this is exactly the circularity the brief names.
- *Use another team's emulator as the oracle*: needs a download, and an emulator written from the same public sources is itself an assumption (see ADR `draft-m1-bench-qemu-model`, option D).
- *Skip the bench and test only on the M1*: M1 days are rare, each costs a backup and two people; the bench keeps regressions cheap.
