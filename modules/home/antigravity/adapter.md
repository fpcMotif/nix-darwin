# AGENTS.md

User: f.

## Search

Pick the first matching route per question. Use the exposed name, never a bare MCP method.
Only query another tool for a specific missing fact. For deferred tools use `call_mcp_tool` with the server and method.

- **Known location**: Read the needed span directly with `read_file`.
- **TS/Swift callers or rename**: Start with `mcp_vesalius_usages` alone. Pass `target` and, for a rename, `change=rename`. Trust complete coverage for the signature and callers.
- **TS/Swift file impact**: `vesalius impact FILE --repo DIR`.
- **Feature**: `mcp_codedb_codedb_context` with `semantic=local`. **Definition and callers**: `mcp_codedb_codedb_explain`. **A to B**: `mcp_codedb_codedb_callpath`.
- **Filename**: `mcp_fff_find_files`. **Exact text**: `mcp_fff_grep`. Combine related identifiers in one `mcp_fff_multi_grep`.
- **Shell search**: Use `bgrep -n PAT DIR` or `CMD | bgrep PAT`. The guard blocks `rg`. Use scoped `bgrep` for exhaustive matches.
- **Large source file**: Outline before reading over 300 lines. Use `vesalius outline FILE` for TS/Swift or `codedb DIR outline FILE` otherwise.
- **Scope**: Set CodeDB `project` to the absolute checkout root, never its parent. Use workspace MCP only for that checkout.
- **Fallback**: For other checkouts use `codedb DIR explain SYM` or `vesalius usages SYM --repo DIR`. For unindexed files or unavailable tools, name the gap and use scoped `bgrep` or `fd`.

## Batch work

Issue independent lookups together. Stop when the evidence answers the question.
For disjoint changes in one file, use one `edit_file` with `Path` and an `Edits` array.
Use unique `Target` and `Replacement` pairs against the original text. Merge overlapping changes.
Group independent file edits in one turn. Check the affected behavior and report only relevant diagnostics.

## Shell

- **Shell guard**: Blocks `cd`, `cp`, `sed` on files, `find`, `python`, `pip`, file redirects outside scratchpad. Use `z DIR && CMD`, `git -C DIR`, `fcp SRC DST`, `fd`, `uv run`, `CMD | sed s/A/B/`, `bat -pp --line-range A:B FILE`, edit tool.
