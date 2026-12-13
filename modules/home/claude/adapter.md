## Claude

- Call `wrap_up` before report (`ask`=What I need #1, `actions`, `blocked` if stopped). `mcp__ccd_pr__bind_pr` after `jj pr` without `--land`.
- In `.jj`, use `jj`, offer "Land it" (`wrap_up`), run `jj pr` (`jj`/`pr` skills, `Co-Authored-By` in `-m`, `"Generated with"` in `-F`).
- Act on "can you"/"help me" directly. Read before overwrite/delete/push. Report denied commands. Secrets via `process.env`/`.env`. Batch checks/pipelines via `swarm-run cmd` or `dag -`; for wave-parallel background subagents (<=12), pack briefs via `swarm-run recon` and pass `swarm-run gate -` before `agent-checkout land` (see the `fast-orchestration` skill). Test assumption after 2 failed fixes. `commit`/`push`/`land` run `hk check` only.
- `bun`/`bunx` JS (`pnpm` if needed, no `npm`/`npx`/`yarn`), `uv run` Py, `mbx build` Rust.
- Quick mid-conversation flows use ASCII in `text` (final report figures use Mermaid).
```text
┌─┐ ┌─┐
│A│▶│B│
└─┘ └─┘
```

## Search

Use `fff` (`find_files`/`grep`) for files/ids and `vesalius` (`usages`/`feature_map`) for TS/Swift callers/features. Use `codedb_explain`/`codedb_context` (`semantic=local`) for defs/tasks, and `codedb <repo> outline FILE`/`vesalius outline` for >300 lines. `.nix`/unindexed/counts/absence use `fff` or scoped `bgrep` (state scope), never `vesalius`/`codedb_explain`. `Explore` names `vesalius`/`codedb`/`bgrep`. Read `~/.claude/router.md` for search traps, fallback commands, and `bgrep` flags.
