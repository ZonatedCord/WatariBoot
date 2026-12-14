# Ralph loop: how to launch it

Ralph is Claude in a loop: at each iteration it receives the same prompt (`PROMPT-phase0.md`), performs **one** task from `TASKS-phase0.md`, verifies, commits on its own branch and starts again. It stops when it writes `<promise>RALPH STOP</promise>` or at the maximum number of iterations.

## Before launching it (checklist)
1. `./tools/install-hooks.sh` (once per clone): blocks direct pushes to `main`.
2. Up-to-date repo and dedicated branch:
   ```sh
   git switch main && git pull --rebase
   git switch -c ralph/f0-gate-a   # or: git switch ralph/f0-gate-a, if it already exists
   git push -u origin ralph/f0-gate-a
   ```
3. Start Claude Code **in the repo folder**, with Opus as the main model. `CLAUDE_CODE_SUBAGENT_MODEL=sonnet` is already set in `~/.claude/settings.json`. When the first agent starts, check in the panel that it really is Sonnet.
4. Nobody else (neither the partner nor another Claude session) must work on the `ralph/f0-gate-a` branch.

## Command
```
/ralph-loop "Run the instructions in ralph/PROMPT-phase0.md" --completion-promise "RALPH STOP" --max-iterations 15
```
- 7 tasks, one per iteration, plus margin for repeated attempts: 15 iterations are enough. Every iteration costs tokens: **do not remove `--max-iterations`.**
- To stop it at any time: `/cancel-ralph`.

## While it runs
- Progress can be read in `ralph/PROGRESS-phase0.md`, also from GitHub, because Ralph pushes after every task.
- Gate B (downloads, QEMU, Windows ISO) it does **not** do: it requires a confirmed backup, at least 100 GB free and human approval.

## When it is done
Ralph opens a PR `ralph/f0-gate-a → main`. A session with Opus is opened, which reviews the PR. Then a human approves and merges (squash).

## M3a night loop (2026-11-10)
Prompt `ralph/PROMPT-m3a.md`, tasks `ralph/TASKS-m3a.md` (T1-T16: fixes from the day-1 measurements, design and code for the first M1 boot of the layer, day-2 procedure, then ACPI/EDK2 for the M1, M3b research and free choice), log `ralph/PROGRESS-m3a.md`. Branch `ralph/m3a-night` (already created and pushed). Plug in the data disk for the QEMU/EDK2/Windows checks.
```
/ralph-loop "Run the instructions in ralph/PROMPT-m3a.md" --completion-promise "RALPH STOP" --max-iterations 40
```
If a usage limit stops the loop, start the same command again in the same session on the same branch: Ralph resumes from `TASKS-m3a.md`/`PROGRESS-m3a.md`.

## G2 night (two windows: 00:00-05:00 and 05:00-10:00)
Prompt `ralph/PROMPT-g2.md`, tasks `ralph/TASKS-g2.md` (G2-1..G2-9: gate G2 in code and on the bench, the layer canary, the day-6 procedure and bundles, a brief for the dedicated DART driver), log and handoff `ralph/PROGRESS-g2.md`. Branch `ralph/g2-night`. Keep the data disk plugged in. Start the same command at 00:00 (window A) and again at 05:00 (window B), each in a fresh session on the branch; window B reads the handoff and closes the night by 10:00.
```
/ralph-loop "Run the instructions in ralph/PROMPT-g2.md" --completion-promise "RALPH STOP" --max-iterations 25
```

## G3 prep (2026-12-14, 10:00-15:00)
Prompt `ralph/PROMPT-g3prep.md`, tasks `ralph/TASKS-g3prep.md` (Main P-1..P-6: day-6 photo path, STATUS cleanup, F-38, `WatariUsbPlatformLib`, `WatariUsbSsdtDxe`, pirq-guard behind a switch; then a Backlog so the window is used to the end), log and handoff `ralph/PROGRESS-g3prep.md`. Branch `ralph/g3-prep` (stacks on `ralph/g2-night`, PR 104), one instance, nobody else on the branch, data disk plugged in. The loop ends only at 14:15 (wrap-up) or on a blocker that stops every task.
```
/ralph-loop:ralph-loop "Run the instructions in ralph/PROMPT-g3prep.md" --completion-promise "RALPH STOP" --max-iterations 40
```

## Keyboard night (2026-12-14/15; Marco sets the session times)
Prompt `ralph/PROMPT-kbd.md`, tasks `ralph/TASKS-kbd.md` (Main N-0..N-9: layer room, keyboard libraries, layer and loader, ehw4 and procedures, EDK2 test driver, bench part 4, WDK build VM on Arthur, `WatariSpiHid.sys`, setup media and bench PE run, hardware-day kit; Backlog B-1..B-7 toward Windows on the Mac; then the loop plans more), log and handoff `ralph/PROGRESS-kbd.md`. Branch `ralph/kbd-night` (stacks on `ralph/g3-prep` and `marco/spi-keyboard-design`). Downloads allowed after the Time Machine check in the prompt. Start it in the worktree that has `ralph/kbd-night` checked out (on 2026-12-14: `.claude/worktrees/ralph-loop-execution-90c096`). Marco starts each session and states its end time and whether it is the last (see the prompt); a lock in `/tmp/watari-ralph-kbd.lock` keeps one instance. Start command:
```
/ralph-loop:ralph-loop "Run the instructions in ralph/PROMPT-kbd.md. Session: end HH:MM, last: yes|no" --completion-promise "RALPH STOP" --max-iterations 60
``` Data disk and power connected, lid open, app open.
