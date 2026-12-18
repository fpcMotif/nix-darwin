# Code search routing and traps

## Tools

- **codedb**: `codedb <repo> tree|file|outline|explain|callpath|context --local`. Fall back to scoped `bgrep`, `bfd`, or Read instead of waiting.
- **vesalius**: `vesalius usages|feature-map|architecture|outline --repo <repo>`.
- **spans**: `swarm-run spans --dir <repo> <file:A:B>... [--grep PAT]` packs numbered spans, >300-line outlines, and grep windows in one call.
- **fff**: `0 exact matches` covers indexed scope only and replies cap (`bgrep -c`/`-l`/`-n` proves completeness). In `REPL`, pass `{ query, path }` (`definitions_only: true` for declarations) or `{ patterns, constraints }` to `tools.mcp__fff__*`. fff takes no `repo` argument and rejects paths outside the session checkout (`path must be inside the indexed checkout`), so search other repos with `bgrep PAT DIR`. Subagents load `fff` via ToolSearch or use `bgrep`.
- **Outside checkout**: `~/.claude/plugins`, `~/.agents`, `~/.codex`, `~/.config`, `/nix/store` need scoped `bgrep` or `bfd -L`.

## bgrep flags

Scope paths/globs explicitly. `-c` counts lines, not matches. `-uu` adds hidden/ignored files (not binaries/symlinks). Never pipe completeness checks to `head` or hide errors.

## Traps

- `codedb` enclosing-function labels err in loops/lambdas. Confirm the span.
- `codedb` skips `node_modules` and >2 MiB files (`bgrep` covers them).
- `codedb search` stops at 200 match lines (even with `--max-results`) and folds case for ASCII only. Use `codedb word` for complete identifier hits, or `bgrep -l` for complete file lists.
- `fff` answers during its first-second scan with partial results and no warning (fff#1044). Treat an early `0 matches` or short list as unproven, and confirm with `bgrep`.
- `fff` `definitions_only` misses `export const x = ({` when the destructured params span lines (fff#1043). On "No matching definitions", run `codedb symbol`.
- Never pass `bgrep -r` (means `--replace`) or `-E` (means `--encoding`).
- `vesalius` and `codedb` are CLIs with no MCP server. `mcp__codedb__*` does not exist.
- `ls` is `eza`, so `ls -t` demands `--time` (use `command ls -t`, or `bfd -x stat`).
- Check comments near client limits for server constants, then `bgrep -w` them.
