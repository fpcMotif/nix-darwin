# AGENTS.md

Land with `jj pr --land`. The nightly 04:30 auto-switch resets the system to `origin/main`, so unlanded edits disappear.

- **Hooks**: Write per-call hooks in C (`pkgs/claude-hooks/claude-hooks.c`, helpers in `hooklib.h`, external-lib hooks beside it like `signpost.c`) and test via `tests/default.nix`.
