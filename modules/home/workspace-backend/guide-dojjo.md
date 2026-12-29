## Parallel checkouts

The workspace backend is dojjo, an experimental layer over JJ workspaces. Worktrunk is not installed.

- **Jujutsu**: In a `.jj` repository, run `djo switch --create NAME`. It prints the new sibling path; run later commands there. Sibling checkouts are for parallel agents only; single-agent tasks use `jj new 'trunk()'` or ask on dirty WIP.
- **Base**: `--create` starts from `trunk()`. Without a remote trunk bookmark that is the empty root commit, so pass `--base REV`.
- **Switch**: Use `djo switch NAME` and `djo list`. Call the result a JJ workspace, never a Git worktree.
- **Cleanup**: Run `jj status` inside the workspace first. Then run `jj workspace forget NAME` and delete its directory.
- **Destructive**: `djo remove`, `djo merge`, and `djo prune` abandon revisions or delete directories. Run them only when the user asks.
- **Git**: In a Git-only repository, colocate the main checkout with `jj git init --colocate`, then follow **Jujutsu**.
- **Subagents**: Pack briefs once with `swarm-run recon DIR --files a,b`. Claude Code's `isolation: "worktree"` runs `agent-checkout create`. In a `.jj` repository it makes a JJ workspace that holds a copy of your uncommitted work. Antigravity subagents still get Git worktrees.
- **Land**: Pipe slice ownership to `swarm-run gate -` until `completeness_ok` and `disjoint_ok` pass before running `agent-checkout land NAME1 NAME2 ...` in the main workspace. Pass one or more JJ workspace names, Git branches, or checkout paths. It moves those commits under `@` and removes the checkouts.
- **Mismatch**: If `djo` runs inside a Git worktree, stop and report it. JJ never initializes inside one.
