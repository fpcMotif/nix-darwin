---
name: jj
description: "Jujutsu VCS, hunk curation, jj pr landing, and Git/gh mapping in .jj repos."
---

# Jujutsu (jj)

`@` amends automatically. Git HEAD tracks `@-`.

## Core loop

| Action | Command | Note |
|---|---|---|
| Status | `jj status` · `jj diff` · `jj diff --stat` | `@` vs `@-` |
| Stack | `jj log -r 'trunk()..@'` · `jj log -n 5` | Branch log |
| Name | `jj describe -m "type(scope): msg"` | Name `@` |
| Commit | `jj commit -m "type(scope): msg"` | Commit `@`, open empty `@` |
| Amend | `jj squash` | Fold `@` into `@-` |
| Switch | `jj new <rev>` · `jj edit <rev>` | Branch or edit `<rev>` |
| Rebase | `jj rebase -d <dest>` · `jj rebase -s <src> -d <dest>` | Conflicts: `jj edit` |
| Undo | `jj restore --from <rev> [paths]` · `jj undo` · `jj op log` | Reversible via op log |

## Pull requests & landing

Single-flight commit, push, PR open/update, merge to trunk, fetch, and advance `@`:

```sh
jj pr <name> -m "type(scope): msg" -t "PR title" -F /path/to/body.md --land
jj pr <name> -m "type(scope): msg" -F /path/to/body.md --land -- path/a path/b
nix run .#martin.jj-pr -- <name> -m "type(scope): msg" -t "PR title" -F /path/to/body.md --land
```

- **Flags**: run `jj pr --help`. Without `-m`, `--land`, or paths: `jj commit -m MSG [PATHS]`, `jj pr <name> -F FILE`, `gh pr merge`.
- **CI gate**: `--land` merges at once. Add `--wait` to merge only after checks pass (failures keep PR open).
- **Dry run**: `jj pr <name> -n` prints base, commits, and diff without pushing.
- **Update PR**: `jj pr <name> -F FILE` (pass `-r @-` after new commits).
- **PR body**: author `-F` with the `pr` skill (Summary, Evidence, Merge Danger).
- **Stacked PRs**: bookmark each layer, run `jj pr NAME -F BODY` bottom first (base becomes layer below), then `gh stack link <pr1> <pr2> <pr3>`. After `jj rebase`, rerun `jj pr` per layer and `gh stack link`. Keep `gh stack init`, `add`, `submit`, `rebase`, and `sync` out of JJ repos. `--land` on a layer merges into the layer below, not trunk.
- **Git-only**: run `jj git init --colocate` at root before `jj pr`. In a Git worktree (`.git` file), use `git push` and `gh pr create`.
- **Done when**: `jj status` shows clean empty `@` on `trunk()`.

## Interactive hunk curation

- `jj split -i [paths]`: partition `@` (`space` toggles, `c` confirms).
- `jj squash -i [--from A --into B]`: move selected hunks across commits.
- `jj absorb`: fold `@` hunks into last touching mutable ancestor.

## Skills written for Git

In `.jj` repos, translate Git commands using `@` as `HEAD` (`@-` when `@` is empty):

| Skill says | Run under JJ |
|---|---|
| `git diff` · `git diff --staged` | `jj diff` |
| `git diff X...HEAD` | `jj diff --from 'fork_point(X \| @)' --to @` |
| `git merge-base A B` | `fork_point(A \| B)` |
| `git log X..HEAD --oneline` | `jj log -r 'X..@' --no-graph -T builtin_log_oneline` |
| `git log --oneline` | `jj log -r '::@' -n 30` |
| `git show REV` | `jj show REV` |
| `git rev-parse REV` | `jj log --no-graph -r REV -T commit_id` |
| `git blame PATH` | `jj file annotate PATH` |
| `git add` + `git commit` | `jj commit -m MSG [PATHS]` |
| `git commit --amend` | `jj squash`, or `jj describe -m MSG` |
| `git checkout -b NAME` · `git switch` | `jj new REV` (bookmark only when pushing) |
| `git stash` | `jj new @-` |
| `git restore PATH` · `git checkout -- PATH` | `jj restore PATH` |
| `git reset --hard` | `jj abandon @`, or `jj undo` |
| `git pull` · `git fetch` + rebase | `jj git fetch && jj rebase -d 'trunk()'` |
| `git push` + `gh pr create` · `gh pr merge` | `jj pr NAME -m MSG -F BODY [--land]` |

Keep Git and `gh` where JJ omits them:

- **GitHub**: `gh issue`, `gh pr view`, `gh pr checks`, comments, `gh api`. Pass PR number and `-R owner/repo` (lookup: `gh pr view BOOKMARK -R owner/repo --json number -q .number`). Use `better-github-skill` for PR snapshots, threads, and CI logs.
- **Pickaxe**: `git log -m -S TEXT`.
- **Git-only tools**: pass commit hashes (`git rev-parse`). Tools reading working state (`impeccable signals`) work directly because Git sees `@` as uncommitted changes.
- **Read vs write**: read-only Git (`git show`, `git diff A B`, `git log`) works on hashes. Route writes through the table or run External Git sync below.

## Bookmarks & Git colocation

- **Init**: `jj git init --colocate`
- **Bookmarks**: `jj bookmark create <name> -r <rev>` · `jj bookmark move <name> --to <rev> --allow-backwards`
- **Push / Sync**: `jj git push --bookmark <name>` · `jj git fetch`
- **Multi-branch merge**: `jj new main <branch> @ -m "merge: land <branch>"`, `jj resolve --list`, `jj bookmark move main --to @ --allow-backwards`, `jj git push --bookmark main`, `jj new main`
- **External Git sync**: `jj git import`, then `git checkout <branch>`.
