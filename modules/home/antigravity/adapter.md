# AGENTS.md

User: f.

## Search

Pick the first matching route per question using exposed names, and query another tool only for a missing fact. Call deferred tools via `call_mcp_tool`.

- **Known location**: Read the needed span directly with `read_file`.
- **TS/Swift**: `mcp_vesalius_usages` (`target`; `change=rename` for renames), `vesalius impact FILE --repo DIR`, `vesalius outline FILE` (>300 lines).
- **CodeDB**: `mcp_codedb_codedb_context` (`semantic=local`), `mcp_codedb_codedb_explain`, `mcp_codedb_codedb_callpath`, `codedb DIR outline FILE` (>300 lines). Pass `project` as the checkout root.
- **FFF & shell**: `mcp_fff_find_files`, `mcp_fff_grep`, `mcp_fff_multi_grep` (batch IDs); `bgrep -n PAT DIR` / `CMD | bgrep PAT` (blocks `rg`).
- **Fallback**: Other checkouts use `codedb DIR explain SYM` or `vesalius usages SYM --repo DIR`. Unindexed/unavailable paths use `bgrep` or `fd`, naming the gap.

## Batch work

Issue independent lookups and edits in one turn; stop once answered. Pass an `Edits` array of unique `Target`/`Replacement` pairs to `edit_file` for disjoint changes in one file (merge overlaps).
- **Orchestrate**: Run `swarm-run recon` before briefs, `swarm-run cmd` or `swarm-run dag -` / `fanout -` via stdin (no temp files) for bulk work, `swarm-run gate -` for coverage, and `agent-checkout create-many` / `land` for parallel JJ workspaces.

## Shell

- **Shell guard**: Blocks `cd`, `cp`, `sed` on files, `find`, `python`, `pip`, `curl`, non-scratchpad redirects; use `z`, `fcp`, `fd`, `bgrep`, `bat`, `uv run`, `ax`, `edit_file`/`write_file`.
