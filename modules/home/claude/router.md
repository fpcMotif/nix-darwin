# Code search routing and traps

## Tools

- **codedb**: `codedb <repo> tree|file|outline|explain|callpath|context --local`. Fall back to scoped `bgrep`, `fd`, or Read instead of waiting.
- **vesalius**: `vesalius usages|feature-map|architecture|outline --repo <repo>`.
- **spans**: `swarm-run spans --dir <repo> <file:A:B>... [--grep PAT]` packs numbered spans, >300-line outlines, and grep windows in one call.
- **fff**: `mcp__fff__find_files` (fuzzy, dirty first), `mcp__fff__grep` (`[def]`), `mcp__fff__multi_grep`. Call those full names; `mcp__fff` alone is the server and errors with `No such tool available`. `0 exact matches` covers indexed scope only and replies cap (`bgrep -c`/`-l`/`-n` proves completeness). Subagents load `fff` via ToolSearch or use `bgrep`.
- **Outside checkout**: `~/.claude/plugins`, `~/.agents`, `~/.codex`, `~/.config`, `/nix/store` need scoped `bgrep` or `fd -L`.

## bgrep flags

Scope paths/globs explicitly. `-c` counts lines, not matches. `-uu` adds hidden/ignored files (not binaries/symlinks). Never pipe completeness checks to `head` or hide errors.

## Traps

- `codedb` enclosing-function labels err in loops/lambdas. Confirm the span.
- `codedb` skips `node_modules` and >2 MiB files (`bgrep` covers them).
- Never pass `bgrep -r` (means `--replace`) or `-E` (means `--encoding`).
- `vesalius` and `codedb` are CLIs with no MCP server. `mcp__codedb__*` does not exist.
- `ls` is `eza`, so `ls -t` demands `--time` (use `command ls -t`, or `fd -x stat`).
- Check comments near client limits for server constants, then `bgrep -w` them.
