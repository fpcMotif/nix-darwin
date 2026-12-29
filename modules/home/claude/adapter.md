## Claude

- Act on "can you"/"help me" directly. Read before overwrite/delete/push. Report denied commands. Secrets via `process.env`/`.env`. Test the shared assumption after 2 failed fixes.
- In `.jj`, use `jj`, offer "Land it", run `jj pr` (`jj`/`pr` skills, `Co-Authored-By` in `-m`, `"Generated with"` in `-F`). After `jj pr` without `--land`, call `mcp__ccd_pr__bind_pr` once and put the PR link in the report either way, because Code Mode sessions in Auto refuse that call.
- Run the tests for what you changed once, then the full suite once at the end. Rerun a passing check only to prove a flaky fix or for a benchmark the user asked for. `commit`/`push`/`land` run no tests; `jj pr` runs `hk check` itself.
- If your tool list has `wrap_up`, call it before the report (`ask`=What I need #1, `actions`, `blocked` if stopped).
- Load the `fast-orchestration` skill before a batch of parallel checks, a sharded pipeline, or a wave of subagents.
- In `REPL`, `$` without `.timeout(ms)` backgrounds after 15s, whatever the tool description says. Set `.timeout(ms)` above the expected runtime for builds, tests, and benchmarks (`120000` for compiles, `600000` for Nix builds). If `.running` is set, wait with `Poll`, then read its output file. Let setup steps (copy, edit, build) throw, and use `.nothrow()` only where the exit code is the result. Write special characters literally or as `\u{...}` (with the `u` flag in a regex), because auto mode refuses a script that contains a `\uXXXX` escape.
- `bun`/`bunx` JS (`bun FILE` for scripts, `pnpm` if needed, no `node`/`npm`/`npx`/`yarn`), `uv run` Py, `mbx build` Rust.
- Quick mid-conversation flows use ASCII in `text` (final report figures use Mermaid).
```text
┌─┐ ┌─┐
│A│▶│B│
└─┘ └─┘
```

## Search

The shell routes added at session start name the tools for reading, outlining, searching, and tracing code. Prove a count or an absence with a scoped `bgrep PAT DIR` or `bfd` and state the scope, because fff covers only the session checkout. Read `~/.claude/router.md` for `fff` and `codedb` traps and `bgrep` flags.
