# AGENTS.md

User: f.

## Search

Use FFF, CodeDB, Vesalius first. Pass `project=<workspace>` to CodeDB MCP. CLI fallbacks are `codedb <repo> file|outline|explain|callpath|context --local` and `vesalius usages|feature-map --repo DIR`.

- **Recon**: Start audits with `codedb <repo> tree` (`vesalius architecture --repo DIR` for TS/Swift).
- **Long file**: `codedb <repo> outline FILE` or `vesalius outline FILE` (TS/Swift) before >300 lines, then read span.
- **Lookups**: Use `find_files` for file names and `grep`/`multi_grep` for identifiers. Use `codedb_explain` for definitions and `vesalius usages SYM --repo DIR` for TS/Swift callers. Use `vesalius feature-map --repo DIR` or `codedb_context` (`semantic=local`) for features. Use `codedb_callpath` for call chains and `codedb_list_dir` or `blsd --tree --depth 2 --gitignore DIR` for folders.
- **Fallback**: Pass `project`/`--repo DIR` for other repos (confirm checkout). For `.nix`, unindexed repos, or server/CLI failure, use scoped `bgrep`, `bfd`, or direct reads, naming the failure.

## Shell

- **Shell guard**: Blocks `cd`, `cp`, `sed` on files, `find`, `python`, `pip`, `curl`, non-scratchpad redirects; use `z`, `fcp`, `bfd`, `bgrep`, `blsd`, `bat`, `uv run`, `ax`, edit tool.
