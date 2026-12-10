# Code search routing and traps

## Tools

- **codedb**: `codedb <repo> tree|file|outline|explain|callpath|context --local`.
- **vesalius**: `vesalius usages|feature-map|architecture|outline --repo <repo>`.
- **fff**: `find_files`, `grep`, `multi_grep`. `0 exact matches` covers indexed scope only and caps output, so `rg -c`/`-l`/`-n` proves completeness. Subagents use `ToolSearch` or `rg`.
- **Outside checkout**: Run scoped `rg` or `fd -L` in `~/.claude/plugins`, `~/.agents`, `~/.codex`, `~/.config`, and `/nix/store`.

## rg flags

Scope paths and globs. `-c` counts lines, not matches. `-uu` adds hidden and ignored files, not binaries or symlinks. Never pass `rg -r` (`--replace`), pipe full checks to `head`, or hide errors.

## Traps

- `codedb` enclosing labels err in loops and lambdas, so check the span.
- `codedb` skips `node_modules` and >2 MiB files (`rg` covers them).
- Check comments near limits for server constants, then `rg -w` them.
