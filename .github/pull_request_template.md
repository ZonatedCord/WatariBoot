<!-- SPDX-License-Identifier: MIT -->
## Summary

<!-- What changes and why. -->

## Issue

Closes #

## Checklist

- [ ] New files start with an `SPDX-License-Identifier` header (MIT for our code, BSD-2-Clause-Patent for EDK2 drivers).
- [ ] Technical claims are tagged **[verified: source]** or **[hypothesis]**.
- [ ] No code copied from GPL projects (Linux, KVM, m1n1 >= 2.0, Asahi) or from NTASP.
- [ ] No Microsoft binaries or code, and no analysis of Microsoft binaries.
- [ ] Tests run, and which ones: <!-- e.g. `make -C el2 test`, `make -C tools/acpigen test`, `el2/boot/run-all.sh` -->
- [ ] Nothing was installed or downloaded, or it is recorded in `docs/INSTALLED.md`.
- [ ] Docs updated where relevant (`docs/STATUS.md` only in milestone or end-of-session PRs, session diary, `docs/FAILURES.md`).
- [ ] The branch is not `main` and follows `<author>/<phase>-<topic>`.
