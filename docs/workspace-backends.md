# Workspace backends: Worktrunk and experimental dojjo

`martin.development.workspaceBackend` selects between `worktrunk` (`wt`, default, Git worktrees) and experimental `dojjo` (`djo`, `aarch64-darwin` only, JJ workspaces). Switching backends never converts or deletes repositories, workspaces, or approvals.

## Semantics and cleanup

- `wt remove` refuses uncommitted changes; `djo remove` abandons the revision and deletes the directory after one confirmation (`-y` skips it).
- `djo switch --create NAME --base REV` defaults `--base` to `trunk()`. In a repository with no remote trunk bookmark, `trunk()` is the empty root commit.
- Clean up a `djo` workspace manually with `jj status` inside it, then `jj workspace forget NAME`, then delete the directory. (`jj workspace forget` preserves the change, bookmark, and files.)

## Precedence, hooks, and untrusted repos

dojjo merges `~/.config/dojjo/config.toml` (Nix-owned, outranks `.config/wt.toml`) with project `dojjo.toml` / `dojjo.local.toml`. Creating a workspace from a secondary workspace nests `repo_path` (e.g. `repo.a.b`).

- **No approval prompt**: unlike `wt` (`~/.config/worktrunk/approvals.toml`), `djo` runs `.config/wt.toml` and `dojjo.toml` hooks immediately without approval, rewriting `wt step NAME` -> `djo run NAME` and `wt ` -> `djo `. Treat `djo` in an untrusted repo like running its setup script. (`ignore-worktrunk-hooks = true` in `dojjo.toml` skips `.config/wt.toml` hooks.)

## `djo merge` footguns

- `djo merge` hangs or fails if both `@` and `@-` carry descriptions (no terminal for `jj squash` editor; recover with `jj op undo`). Commit work cleanly first.
- `djo merge` runs `jj workspace forget @`, which jj treats as a literal workspace name `"@"` and ignores (`Warning: No such workspace: "@"`). Nix sets `merge.remove = false` so the directory survives; run `jj workspace forget NAME` and delete the directory manually.

## Rollback

Set `martin.development.workspaceBackend = "worktrunk"` and switch. Existing JJ workspaces remain registered on disk (`jj workspace list`). Use `agent-checkout land NAME` to land any orphaned subagent checkout (including Antigravity Git worktrees) into `@`.
