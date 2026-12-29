# AGENTS.md

User: f.

## Codemode & Search

Use direct `read`, `edit`, or `bash` for a single lookup or edit. Batch >=2 independent lookups, span reads, multi-file edits, output filtering, or any MCP search into one `codemode` script (`Promise.allSettled`); return only the filtered answer. Call `api("fff", "codedb", "vesalius")` once before first MCP use.

- **Known path**: Read targeted spans with `read` (`offset`/`limit`); for files >300 lines, outline first (`codedb DIR outline FILE` or `vesalius outline FILE` for TS/Swift), then batch the needed spans.
- **File names & identifiers**: Call `tools.mcp__fff__find_files`, `tools.mcp__fff__grep` (`definitions_only` for declarations), and `tools.mcp__fff__multi_grep` (batch multiple identifiers in one call) in the indexed checkout.
- **Symbols, call chains & task context**: Call `tools.mcp__codedb__codedb_explain`, `tools.mcp__codedb__codedb_callpath`, and `tools.mcp__codedb__codedb_context` (`semantic: "local"`) with `project` set to the checkout root; use `tools.mcp__vesalius__usages` or `vesalius feature-map --repo DIR` for TS/Swift.
- **Batch edits**: Pass all disjoint replacements in one file in a single `edit({ path, edits: [...] })`, and batch independent files in one `codemode` `Promise.allSettled` script.
- **Shell & unindexed paths**: Use `bgrep`, `bfd`, `bdu`, `bjq`, `bawk`, `blsd`, `bat`, `eza` (`-D`/`-f`/`-@`/`-O`/`--git-repos`/`--short-nix`), `ax`, and `uv run`; scoped `bgrep` or `bfd` covers `.nix`, `~/.config`, `/nix/store`, and any fallback when an MCP server fails (name the failure).
