#!/bin/sh
# SPDX-License-Identifier: MIT
# Run once after cloning: enables the versioned git hooks of the project.
git config core.hooksPath .githooks && echo "Hooks enabled (.githooks)."
