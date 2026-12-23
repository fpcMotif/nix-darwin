## Claude

- Call `wrap_up` before report (`ask`=What I need #1, `actions`, `blocked` if stopped). `mcp__ccd_pr__bind_pr` after `jj pr` without `--land`.
- In `.jj`, use `jj`, offer "Land it" (`wrap_up`), run `jj pr` (`jj`/`pr` skills, `Co-Authored-By` in `-m`, `"Generated with"` in `-F`).
- Act on "can you"/"help me" directly. Read before overwrite/delete/push. Report denied commands. Secrets via `process.env`/`.env`. Batch repo checks, multi-span reads, and pipelines via `swarm-run verify`, `swarm-run spans`, `swarm-run cmd`, or `dag -`; for wave-parallel background subagents (<=12), pack briefs via `swarm-run recon` and pass `swarm-run gate -` before `agent-checkout land` (see the `fast-orchestration` skill). Test assumption after 2 failed fixes. `commit`/`push`/`land` run no tests; `jj pr` runs `hk check` itself.
- In `REPL`, `$` without `.timeout(ms)` backgrounds after 15s, whatever the tool description says. Set `.timeout(ms)` above the expected runtime for builds, tests, and benchmarks (`120000` for compiles, `600000` for Nix builds). If `.running` is set, wait with `Poll`, then read its output file. Let setup steps (copy, edit, build) throw, and use `.nothrow()` only where the exit code is the result. Write special characters literally or as `\u{...}` (with the `u` flag in a regex), because auto mode refuses a script that contains a `\uXXXX` escape.
- `bun`/`bunx` JS (`bun FILE` for scripts, `pnpm` if needed, no `node`/`npm`/`npx`/`yarn`), `uv run` Py, `mbx build` Rust.
- Quick mid-conversation flows use ASCII in `text` (final report figures use Mermaid).
```text
┌─┐ ┌─┐
│A│▶│B│
└─┘ └─┘
```

## Search

In `REPL`, read and edit files via native `file(path).slice(offset, limit)`, `file(path).text()`, `edit(path, [[old, next]])`, and `write(path, text)`. Outline files >300 lines first via `vesalius outline FILE --repo DIR` (TS/Swift) or `codedb DIR outline FILE`, and trace symbols via `codedb DIR explain|callpath|context --local` or `vesalius usages TARGET --repo DIR`. Locate declarations and files in the session checkout via `tools.mcp__fff__grep({ query, path, definitions_only })`, `tools.mcp__fff__multi_grep({ patterns, constraints })`, and `tools.mcp__fff__find_files({ query, path })` (call those full names because `mcp__fff` alone is the server). fff takes no `repo` argument and indexes only the session checkout, so search any other repo with `bgrep PAT DIR`. Use scoped `bgrep PAT DIR` (state scope) and `bfd` for unindexed paths and count or absence proofs. Read `~/.claude/router.md` for `fff` and `codedb` traps and `bgrep` flags.
