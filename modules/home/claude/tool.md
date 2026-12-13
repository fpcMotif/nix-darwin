# Tooling (Claude adapter)

## Claude tools

- **Batch**: Send independent Edits together, one Edit per site.
- **Transform**: Dry-run `sg`, apply with `sg -U`.
- **Timeout**: 600s for Nix builds (otherwise rely on the default timeout).
- **Background**: `run_in_background` resumes on exit. `Read` output only for a reason. Prefer bounded `Monitor` until-loops over foreground `sleep`.
- **Lifetime**: Foreground subagent shell jobs stop on final reply (`claude -p` ~5s later).
- **Spans**: Read the span around a `bgrep` hit so wrapped lines stay visible.
- **Orchestrate**: Run `swarm-run recon` before briefs, `swarm-run cmd` or `swarm-run dag -` / `fanout -` (stdin or `--spec`, `--resume` skips passing shards), and `swarm-run gate -` for coverage. Batch JJ checkouts with `agent-checkout create-many` / `land NAME1 NAME2 ...`.
- **Review**: Use the `code-review` skill and `hunk`.
