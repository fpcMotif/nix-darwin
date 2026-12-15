## Claude

- Call `wrap_up` before report (`ask`=What I need #1, `actions`, `blocked` if stopped). `mcp__ccd_pr__bind_pr` after `jj pr` without `--land`.
- In `.jj`, use `jj`, offer "Land it" (`wrap_up`), run `jj pr` (`jj`/`pr` skills, `Co-Authored-By` in `-m`, `"Generated with"` in `-F`).
- Act on "can you"/"help me" directly. Read before overwrite/delete/push. Report denied commands. Secrets via `process.env`/`.env`. Batch repo checks, multi-span reads, and pipelines via `swarm-run verify`, `swarm-run spans`, `swarm-run cmd`, or `dag -`; for wave-parallel background subagents (<=12), pack briefs via `swarm-run recon` and pass `swarm-run gate -` before `agent-checkout land` (see the `fast-orchestration` skill). Test assumption after 2 failed fixes. `commit`/`push`/`land` run no tests; `jj pr` runs `hk check` itself.
- `bun`/`bunx` JS (`pnpm` if needed, no `npm`/`npx`/`yarn`), `uv run` Py, `mbx build` Rust.
- Quick mid-conversation flows use ASCII in `text` (final report figures use Mermaid).
```text
┌─┐ ┌─┐
│A│▶│B│
└─┘ └─┘
```

## Search

`bgrep PAT DIR` and `bfd` are the default. Use `mcp__fff__grep` (full name; `mcp__fff` alone is the server, not a callable tool) for a declaration by name (`definitions_only`), and `mcp__fff__find_files` for a fuzzy filename, in the indexed checkout. Scoped `bgrep` (state scope) is the only proof of a count or an absence. Read `~/.claude/router.md` for call graphs and outlines (`codedb`, `vesalius`), traps, and `bgrep` flags.
