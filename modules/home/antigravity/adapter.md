# AGENTS.md

User: f.

## Search

Pick the first matching route per question using exposed names, and query another tool only for a missing fact. Call deferred tools via `call_mcp_tool`.

- **Known location**: Read the needed span directly with `read_file`.
- **TS/Swift**: `mcp_vesalius_usages` (`target`; `change=rename` for renames), `vesalius impact FILE --repo DIR`, `vesalius outline FILE` (>300 lines).
- **CodeDB**: `mcp_codedb_codedb_context` (`semantic=local`), `mcp_codedb_codedb_explain`, `mcp_codedb_codedb_callpath`, `codedb DIR outline FILE` (>300 lines). Pass `project` as the checkout root.
- **FFF & shell**: `mcp_fff_find_files`, `mcp_fff_grep`, `mcp_fff_multi_grep` (batch IDs); `bgrep -n PAT DIR` / `CMD | bgrep PAT`, or `swarm-run spans --dir DIR <file:A:B>... [--grep PAT]` for multi-span reads.
- **Fallback**: Other checkouts use `codedb DIR explain SYM` or `vesalius usages SYM --repo DIR`. Unindexed/unavailable paths use `bgrep` or `bfd`, naming the gap.

## Batch work

Issue independent lookups and edits in one turn; stop once answered. Pass an `Edits` array of unique `Target`/`Replacement` pairs to `edit_file` for disjoint changes in one file (merge overlaps).

## Shell

- **Shell guard**: Rewrites `cd DIR && CMD`, `cp`, `sed -n 'A,Bp'`, `ls`/`lsd`/`eza` (keeping `eza` for `-D`, `-f`, `-@`, `-O`, `--git-repos`, `--short-nix`), `rg`, `grep -r`, `find DIR -name PAT`, `git init`, `git worktree add`, and `${PIPESTATUS[N]}` in place. Blocks `python`/`pip` (use `uv run`), `curl` (use `ax`), `tsc`/`eslint`/`prettier` (use `bun`), TUI commands, and non-scratchpad shell file writes (use `edit_file`/`write_file`).
