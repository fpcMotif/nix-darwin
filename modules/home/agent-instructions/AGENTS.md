# AGENTS.md (shared adapter)

User: f.

## Search

Search with FFF, CodeDB, and Vesalius first: one call returns a ranked, bounded answer. Always pass `project=<workspace>` on every CodeDB MCP call. When a server is absent, use the CLI: `codedb <repo> file NAME`, `outline FILE`, `explain SYM`, `callpath FROM TO`, `context --local TASK`, `vesalius usages SYM --repo DIR`, `vesalius feature-map "QUESTION" --repo DIR`.

- **Recon**: Start a codebase survey or audit with `codedb <repo> tree` (or `vesalius architecture --repo DIR` for TS/Swift) before reading source files.
- **Long file**: Run `codedb <repo> outline FILE` (Zig, Rust, Go, C, TS, Python) or `vesalius outline FILE` (TS, Swift) before reading a code file over 300 lines, then read only the needed span.
- **Known path**: Read the needed span directly.
- **File name**: FFF `find_files` with one or two terms.
- **Identifier**: FFF `grep`; batch spellings in one `multi_grep`.
- **Symbol**: CodeDB `codedb_explain`, or `vesalius usages SYM --repo DIR` for TS/Swift callers and imports.
- **Feature**: CodeDB `codedb_context` (`semantic=local`, `project=<workspace>`) or `vesalius feature-map "QUESTION" --repo DIR` (TS/Swift).
- **Call chain**: CodeDB `codedb_callpath`.
- **Task**: CodeDB `codedb_context` (`semantic=local`, `project=<workspace>`); run it in parallel with `vesalius feature-map --repo DIR` (TS/Swift) to gather relevant files in one turn.
- **Folder**: CodeDB `codedb_list_dir` or `eza --tree -L 2 DIR`.
- **Other repo**: Pass its path as `project` (CodeDB) or `--repo DIR` (Vesalius); confirm the checkout before editing.
- **Fallback**: After the servers and the CLI fail, use scoped `rg`, `fd`, or direct reads, and name the failure.

## Shell

- **Shell guard**: A hook denies `cd`, `cp`, `sed` on a file, `find`, `python`, `pip`, and `echo` or `printf` into a file outside the session scratchpad. Run a command elsewhere with `z DIR && CMD` or the tool's own directory flag, such as `git -C DIR`. Copy with `fcp SRC DST`. Find files with `fd`. Run Python with `uv run`. Rewrite a stream with `CMD | sed s/A/B/`. Read a span with `bat -pp --line-range A:B FILE`. Change files with the edit tool.
