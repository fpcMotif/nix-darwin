# Development routing (Claude adapter)

## Claude tools

- **Batch**: Send independent Edits together, one Edit per site.
- **Transform**: Dry-run `sg` and apply with `sg -U`.
- **Timeout**: Use 120s for tests, 30s for net, and 600s for Nix builds.
- **Background**: `run_in_background` resumes on exit. Read output only for a reason. Use bounded `Monitor` until-loops (`sleep` is blocked).
- **Lifetime**: Foreground subagent shell jobs stop on the final reply (`claude -p` ~5s later). Finish shell work first.
- **Spans**: Read the span around an `rg` hit so wrapped lines stay visible.
- **Review**: Use the `code-review` skill, `better-github-skill`, and `hunk`.
- **Hooks**: Write per-call hooks in C (`pkgs/claude-hooks/claude-hooks.c`, `hooklib.h`, and sibling hooks like `prompt-router.c`) and test via `tests/default.nix`.
