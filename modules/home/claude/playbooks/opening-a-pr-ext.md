---
extends: opening-a-pr
when: Opening or updating PRs in colocated .jj or Git workspaces.
---

- **Replace** "Work from a git worktree off trunk, and keep unrelated work out of it. Rebase into small, landable commits. Run `/deslop` over the diff before commit." with: In `.jj` repos, use `jj` workspaces (`agent-checkout`) instead of `git worktree`, run `simplify` over the diff before commit if not already run in the preceding playbook, inspect review threads with `better-github-skill`, and pass `--land` to `jj pr` only when landing is requested.
- **Replace** "Body: a one-minute briefing under 40 lines with these `##` headings in order, dropping empty ones: `## Why`, `## What changed`, `## Scope`, `## Tradeoffs` (only rejected alternatives a reviewer would otherwise ask about), `## Blast Radius`, `## Verification`." with: Body: write the PR body with the `pr` skill (`## Summary`, `## Evidence`, `## Merge Danger`) and pass `-F FILE` to `jj pr`.
