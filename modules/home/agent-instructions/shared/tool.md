## Command routing

Use purpose-built tools when exposed, else fallback.

| Job | Command |
| --- | --- |
| Read span | `bat -pp FILE`, `bat -pp --line-range A:B FILE` |
| List dir | `blsd -la DIR`, `blsd --tree --depth 2 --gitignore DIR` (`eza` for `-D`, `-f`, `-@`, `-O`, `--git-repos`, `--short-nix`) |
| Find files | `bfd PATTERN DIR` |
| Text search | `bgrep -n PAT DIR` |
| Copy files | `fcp SRC DST` |
| Run in dir | `z DIR && CMD`, `git -C DIR`, `make -C DIR`, `bgrep PAT DIR` |
| Disk/procs/sys | `bdu`, `procs`, `btm` |
| JSON/fields | `bjq`, `bawk` |
| HTTP/diff/bench | `ax URL`, `delta`, `hyperfine` |
| GitHub repo facts, new branch | `gh-repo-facts OWNER/REPO...`, `gh-repo-facts create-branch OWNER/REPO BRANCH` |
| AST search | `sg -p 'PAT' --lang LANG` |
| Parallel checks | `swarm-run cmd --named a="CMD1" b="CMD2"` |

Cap exploratory listings with `head -n 20` (never counts, absence checks, or `gh` output). Narrow lookups >10s. Read numbered spans (Read or `bat -pp -r A:B`) for `file:line`.
Triage logs via `bgrep -n -m 30 'error|FAIL|✘|\*\*\*|exited with code' LOG` and `bgrep -o '\([a-zA-Z]+\)' LOG | sort | uniq -c`. Read passing output only for counts/timings.

## Waiting and background work

Launch once, let runner wait, inspect for a reason, verify first.
- **Launch**: Short jobs foreground, independent work background (keep ID/path). Finish shell work before subagents or `claude -p` exit.
- **No polling**: Skip `sleep`, `ps`/`pgrep`/`top`, status loops, watcher agents. Inspect on request, failure, or missed deadline.
- **Condition**: Poll readiness only via one bounded check with deadline. Verify terminal status and output.
- **Timing bugs**: Reproduce by injecting the delay (proxy or fake clock). Ask before generating load.

## Code search

1. **Scope**: Search one repo (`~/devv` holds 65k files).
2. **Fallback**: `codedb <repo> file|explain|context --local` without MCP.
3. **Words**: Anchor via ranked search, then inspect symbol/file.
4. **Exhaustive**: `bgrep` proves counts/absence (name scope). Ranked search never proves absence.

## Project environments

Run `.envrc` commands via `direnv exec . CMD`. Ask before `direnv allow`.

## Shell

Zsh keeps unquoted vars as one word, so pass arrays (`cmd "${args[@]}"`). `python -m cProfile` exits 0 on failure, verify without it or check `error:`.

## mise

Run `mise.toml` tools via `mise exec -- CMD`, tasks via `mise run TASK`. `mise install` once. Pin via `mise use TOOL@VER`.

## Nix

macOS `nix`/`nix-build`/`nix-shell` run `iets` (`iets: falling back to nix: REASON` is normal). Check edits with `nix eval --raw .#ATTR.drvPath`. On doubt, compare `/run/current-system/sw/bin/nix` (`~/nix-config/flake.nix`).

## Environment variables

`.env.schema` uses Varlock (`@type`, `@sensitive`). Regen types via `varlock codegen` (`bun run prepare`), validate via `varlock load`, scan via `varlock scan`. Keep `.env` off in `mise.toml` (`_.dotenv = false`) and `bunfig.toml` (`env = false`). Add Varlock via `~/.agents/skills/varlock-setup/SKILL.md`.

## Execution style & Code Mode

Batch independent checks via `swarm-run cmd`, dependent or sharded pipelines by piping JSON to `swarm-run dag -` or `swarm-run fanout -` (`--resume FILE` skips cached passes), and in-process data work in the host code tool. Load the `fast-orchestration` skill for JSON schemas and subagent gates. Gather status/diffs/logs in one pass, chain VCS (`jj pr ... --land`).

## Version control

- **JJ**: Detect `.jj` first. Use `jj` in `.jj` repos (`jj git init --colocate` for new/Git repos, never in Git worktrees). Follow the `jj` skill and `pr` skill.
- **Commits**: Read diff first, use `type(scope): message`. Run `jj diff --stat` before `jj squash PATH...`. List lost merged PRs and ask before taking one conflict side.
- **History**: Search merges (`jj log -r '::@ & files(PATH)'`, `git log -m -S TEXT`). Use `gh` when no host tool applies.

## Human review evidence

Review diff or `hunk skill path`. Cite lines, attach screenshots/output, sync views and `jj log --no-graph -r REV -T commit_id` hashes. Use `calldiff diff BASE TARGET` only when call graphs change. Use the `better-github-skill` skill (`-R owner/repo`, posting needs auth).

## Git hooks

`hk install` is global. Opt in via `hk init` (`hk.pkl`, `mise use hk`). Run `hk check` (`--all`) or `hk fix`. `jj pr` runs `hk check` on base..head before pushing. `HK=0` only when asked.
