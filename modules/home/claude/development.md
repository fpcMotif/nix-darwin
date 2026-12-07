# Development routing (Claude adapter)

## Claude tools

- **Batch**: Submit independent Edits together. Use one Edit per site.
- **Transform**: Dry-run structural replacements with `sg`, then apply them with `sg -U`.
- **Timeout**: Use 120 seconds for tests, 30 seconds for networks, and 600 seconds for Nix builds.
- **Background**: `run_in_background` returns a task ID and output path and re-invokes this session when the job exits. `Read` that file for a reason, not to wait.
- **Condition**: For readiness without a completion event, arm `Monitor` with a bounded until-loop. Foreground `sleep` is blocked.
- **Lifetime**: A foreground subagent's shell job stops at its final response. Under `claude -p`, background jobs end about five seconds after the final result. Finish required shell work before either point.
- **Spans**: An `rg` line hit drops an item's wrapped lines. Read the span it lands in.
- **Review**: Use the `code-review` skill, the `better-github-skill` skill, and the `hunk` CLI for their named branches.
- **Hooks**: Write a hook that runs on every tool call or prompt in C, because C starts in about 3 ms and bun in about 10 ms. Add it as a subcommand of `pkgs/claude-hooks/claude-hooks.c`. Give it its own binary beside that file when it links a library, as `prompt-router.c` links libcurl. Shared JSON and buffer helpers are in `pkgs/claude-hooks/hooklib.h`. Test the binary as a black box from a check in `tests/default.nix`.
