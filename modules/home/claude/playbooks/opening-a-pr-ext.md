---
extends: opening-a-pr
when: Opening or updating PRs in colocated .jj or Git workspaces.
---

- **Replace** "Work from a git worktree off trunk, and keep unrelated work out of it. Rebase into small, landable commits. Run `/deslop` over the diff before commit." with: In `.jj` repos, use `jj` workspaces (`agent-checkout`) instead of `git worktree`, run `simplify` over the diff before commit, inspect threads with `better-github-skill`, write the PR body with `pr`, and land with `jj pr --land`.
