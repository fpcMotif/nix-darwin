# Tooling (Claude adapter)

## Claude tools

- **REPL**: Read and edit files via `file(path).slice(offset, limit)`, `edit(path, [[old, next]])`, and `write(path, text)` so file permissions and `doc-lock` apply, and batch `tools.mcp__fff__*` lookups with `Promise.allSettled`.
- **Batch**: Send independent Edits together, one Edit per site.
- **Transform**: Dry-run `sg`, apply with `sg -U`.
- **Timeout**: Default shell timeout is 15s (auto-backgrounds on expiry). Pass `.timeout(120000)` for compiles/checks over 15s, and `600000` for Nix builds.
- **Background**: `run_in_background` resumes on exit. `Read` output only for a reason. Prefer bounded `Monitor` until-loops over foreground `sleep`.
- **Lifetime**: Foreground subagent shell jobs stop on final reply (`claude -p` ~5s later).
- **Spans**: Read the span around a `bgrep` hit so wrapped lines stay visible, or pack multi-file ranges and >300-line outlines via `swarm-run spans`.
- **Review**: Use the `code-review` skill and `hunk`.
