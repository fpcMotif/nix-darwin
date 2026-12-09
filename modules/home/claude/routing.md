# Code search routing: tool semantics and traps

Reference behind the Search section of `~/.claude/CLAUDE.md` for edge cases and tool traps.

## MCP or CLI

codedb MCP startup can lag on cold index, while its CLI is instant. `codedb` returns `SnapshotLoadFailed` on an unindexed repo; run `codedb <repo> outline FILE` or `codedb <repo> search TEXT` first, then pass `project=<repo>`.

Do not wait or retry solely to enforce routing when MCP is warming up or stale: fall back to scoped `rg`, `fd`, or Read.

- codedb: `codedb_explain` for a symbol; `codedb_context` only with `semantic=local` (the default sends snippets to a remote reranker).
- fff: `find_files` (fuzzy names, git-dirty first), `grep` (plain identifier, marks `[def]`), `multi_grep` (literal OR). `0 exact matches` means none in indexed scope, not absence from the whole checkout; replies are capped (`rg -c`, `rg -l`, or untruncated `rg -n` for completeness). fff has no CLI inside subagents: load MCP via ToolSearch or use `rg`.
- Outside the checkout (`~/.claude/plugins`, `~/.agents`, `~/.codex`, `~/.config`, `/nix/store`): fff refuses them and codedb/vesalius skip them; use scoped `rg`/`fd -L` to follow skill symlinks.

## rg flags

Scope paths and globs explicitly. `-c` counts matching lines, not occurrences. For completeness checks, account for ignore rules and read errors; `-uu` covers hidden/ignored files but not binaries/symlinks. Never pipe completeness checks through `head`, suppress errors, or treat an error as zero matches.

## Traps

- codedb's enclosing-function labels are wrong inside loops and lambdas; read the call-site span to confirm.
- codedb skips `node_modules` and files over 2 MiB; `rg` covers them.
- `rg -r` means `--replace`; never pass it.
- A client-side limit is often mirrored by a differently named server constant joined only by a comment: after locating one, `rg -w` the identifier its comment names.
