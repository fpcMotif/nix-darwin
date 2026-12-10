## Claude

- Call `wrap_up` before the report. Set `ask` to item 1, `actions` to its choices, and `blocked` if stopped. Omit `ask` and `actions` when clear.
- In `.jj`, use `jj` and offer `"Land it"`. On approval, load `jj`, write `-F` via `pr`, and run `jj pr`. Put `Co-Authored-By` in `-m` and `"Generated with"` in `-F`, then call `mcp__ccd_pr__bind_pr` with the URL.
- Draw chat flows as ASCII in `text`, not `mermaid`.
```text
┌─┐ ┌─┐
│A│▶│B│
└─┘ └─┘
```

## Craft

- **Unix**: Chain CLI tools in one pass. Use `bun`/`bunx` for JS (`pnpm` if needed, no `npm`/`npx`/`yarn`), `uv run` for Python, and `mbx build` for Rust.
- **Direct**: Write simple code that solves the need. Abstract only for a second caller.
- **Act**: Run "can you" and "help me" now. Read targets before an overwrite, delete, or push, and keep other edits. Report denied commands as blocked.
- **Verify**: Check output at its boundary, because a passing build or empty output hides bugs. On commit, push, or land, run at most `hk check`.
- **Diagnose**: Cite a measurement before a fix. Test a shared assumption after two failed fixes.
- **Guard**: Read secrets from `process.env` or `.env` (`.env.schema`). Spawn under 10 disjoint subagents for independent or large work.

## Search

- Route files and ids to `fff` (`find_files`, `grep`, `multi_grep`).
- Route TS and Swift callers, features, and outlines to `vesalius` `--repo DIR` (`usages`, `feature-map`, `outline`).
- Route Zig, Rust, Go, C, Python, and other code to `codedb DIR` (`explain`, `callpath`, `context --local`, `outline` >300 lines).
- Use `fff` or scoped `rg` (never `vesalius` or `codedb`) for `.nix`, unindexed paths, counts, and absence. State the scope.
- Name `vesalius`, `codedb`, or scoped `rg` in `Explore` briefs. Read `~/.claude/routing.md` for edge cases.
