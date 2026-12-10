# Code search routing and traps

Reference for `~/.claude/CLAUDE.md` search traps.

## MCP or CLI

Cold `codedb` MCP lags while CLI is instant. On `SnapshotLoadFailed`, run `codedb <repo> outline FILE` or `search TEXT`, then pass `project=<repo>`. Fall back to scoped `bgrep`, `fd`, or Read instead of waiting.

- **codedb**: `codedb_explain` for symbols. Pass `semantic=local` to `codedb_context`.
- **fff**: `find_files` (fuzzy, dirty first), `grep` (`[def]`), `multi_grep`. `0 exact matches` covers indexed scope only and replies cap (`bgrep -c`/`-l`/`-n` proves completeness). Subagents load `fff` via ToolSearch or use `bgrep`.
- **Outside checkout**: `~/.claude/plugins`, `~/.agents`, `~/.codex`, `~/.config`, `/nix/store` need scoped `bgrep` or `fd -L`.

## bgrep flags

Scope paths/globs explicitly. `-c` counts lines, not matches. `-uu` adds hidden/ignored files (not binaries/symlinks). Never pipe completeness checks to `head` or hide errors.

## Traps

- `codedb` enclosing-function labels err in loops/lambdas. Confirm the span.
- `codedb` skips `node_modules` and >2 MiB files (`bgrep` covers them).
- Never pass `bgrep -r` (means `--replace`).
- Check comments near client limits for server constants, then `bgrep -w` them.
