## Parallel checkouts

- **Clone**: Use `jj git clone URL PATH`. Keep unfamiliar repositories outside automatically trusted direnv roots.
- **JJ**: Create parallel JJ checkouts for multi-agent work only, never single-agent tasks (use `jj new 'trunk()'` or ask when another session holds dirty WIP) and never under `/tmp`. Use `agent-checkout create-many NAME1 NAME2 ...` (prints `NAME<TAB>PATH` and clones `.worktreeinclude`), or `jj workspace add --name NAME ../REPO.NAME`. Never initialize JJ inside a Git worktree.
- **Git**: In a Git-only repository, colocate the main checkout with `jj git init --colocate`, then follow **JJ**. Use `wt switch --create BRANCH` only when the user asks for a Git worktree.
- **Cleanup**: `wt remove BRANCH` refuses uncommitted changes. Pass `--force` only when the user asks.
- **Subagents**: Pack briefs once with `swarm-run recon DIR --files a,b`. Claude Code's `isolation: "worktree"` runs `agent-checkout create`, which creates a JJ workspace copying uncommitted work in `.jj` repos (Antigravity subagents get Git worktrees unless pointed at `agent-checkout create-many` paths). Inspect active checkouts with `agent-checkout status`.
- **Land**: Pipe slice ownership to `swarm-run gate -` until `completeness_ok` and `disjoint_ok` pass, then run `agent-checkout land NAME1 NAME2 ...` in the main workspace to rebase commits under `@` and remove the checkouts.
