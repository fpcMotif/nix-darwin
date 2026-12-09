## Command routing

Use a purpose-built tool before its shell equivalent. Confirm the session exposes it; use the documented fallback when absent.

| Job | Command |
| --- | --- |
| Read a file or span | `bat -pp FILE`, `bat -pp --line-range A:B FILE` |
| List a directory | `eza -la DIR`, `eza --tree -L 2 DIR` |
| Find files outside FFF's root | `fd PATTERN DIR` |
| Exhaustive text search | `rg -n PAT DIR` |
| Copy files | `fcp SOURCE DESTINATION` |
| Run a command in another directory | `z DIR && COMMAND`, or the tool's own flag: `git -C DIR`, `make -C DIR`, `rg PAT DIR` |
| Disk usage | `dust` |
| Processes | `procs` |
| CPU and memory | `btm` |
| HTTP | `ax URL` |
| View a diff | `delta` |
| Time a command | `hyperfine` |
| Structural search | `sg -p 'PATTERN' --lang LANGUAGE` |

Bound discovery output with `head -n 20`. Narrow a lookup that exceeds ten seconds.

Read source code as a numbered span (the Read tool, or `bat -pp -r A:B`), so you can cite and edit `file:line`. Keep `head` and `tail` for command output.

Read a long log as a verdict. A tail shows only the last step, and a chain joined with `;` exits 0 after an earlier step fails.

1. Get every step's status and failure lines in one call: `rg -n -m 30 'error|FAIL|✘|\*\*\*|exited with code' LOG`.
2. When one error repeats, count it per rule: `rg -o '\([a-zA-Z]+\)' LOG | sort | uniq -c`.
3. Read passing output only when a count or a timing is the question.

Use `ax` for HTTP. Use `curl` only after `ax` lacks the capability or returns a concrete failure.

## Waiting and background work

Launch once, let the runner wait, inspect only for a reason, verify before reporting success.

- **Launch**: Start each job once. Run short commands and immediate dependencies in the foreground. Use managed background execution when independent work can continue; keep the task ID and output path.
- **Continue**: While a job runs, do independent work. When none remains and the runner resumes this session on completion, end the turn; dependent work stays pending. Finish required shell work before a foreground subagent or one-shot run ends.
- **Waiting calls**: `sleep`, repeated `ps`/`pgrep`/`top`, repeated status checks, and rereads of an unfinished log are turns spent on the clock; skip them. A second timer, watcher, or agent whose purpose is waiting is the same call in disguise. A running job is not a reason to restart it.
- **Inspect for a reason**: a user request, a specific failure or stall to diagnose, or a completion missing past its deadline. An unchanged check needs a new reason.
- **Condition, not clock**: For readiness or an external system without a completion event, wait on the condition, not the clock. Use one bounded operation with a deadline and explicit success and failure states.
- **Verify**: After completion, read the terminal status and the relevant output before claiming success. A launch, a partial log, or elapsed time is not a result.

## Code search

The Search section of the host guide names the first tool for each case. These rules hold on every host. Stop when the evidence supports action.

1. **Scope**: Search inside one repository. The `~/devv` umbrella holds 65k files of sibling checkouts.
2. **Fallback**: Without the MCP servers, run `codedb <repo> file NAME`, `codedb <repo> explain SYM`, or `codedb <repo> context --local TASK`.
3. **Words**: When no name is known, use ranked search to find an anchor, then inspect its symbol or file.
4. **Exhaustive**: Use `rg` for every mention, count, or absence claim. Name the searched scope.

Ranked results alone cannot prove absence.

## Project environments

- Agent shells never run direnv's prompt hook. In a project with `.envrc`, run commands through `direnv exec . COMMAND`.
- If direnv reports a blocked `.envrc`, ask the user. `direnv allow` runs the file's code.

## Shell

- On the Mac, agent shells run zsh, which keeps an unquoted variable as one word. Pass an argument list as an array: `args=(audit --edition facsimile); cmd "${args[@]}"`.
- `python -m cProfile` exits 0 when the profiled script fails. Run the command once without the profiler, or read the log for `error:`.

## mise

- mise is not activated in agent shells. In a project with `mise.toml`, run its tools with `mise exec -- COMMAND` and its tasks with `mise run TASK`.
- Run `mise install` once to fetch the versions the project pins.
- Pin a new tool in the project with `mise use TOOL@VERSION`. The global mise config belongs to the user.

## Nix

On the Mac, `nix`, `nix-build`, and `nix-shell` are iets, a faster Rust Nix client. Linux hosts, commands run under `sudo`, and the daemon run the real Nix.

- **Use**: Run `nix` as usual. iets runs what it implements and hands the rest to the real Nix. A stderr line `iets: falling back to nix: REASON` marks a handoff, not an error.
- **Check a change**: Run `nix eval --raw .#ATTR.drvPath` before a build. iets caches evaluations, so a repeat eval of unchanged files returns in milliseconds.
- **Doubt**: When iets fails or an answer looks wrong, rerun the same command with `/run/current-system/sw/bin/nix`. If the two differ, report both outputs as an iets bug. The pin is the `iets` input in `~/nix-config/flake.nix`.

## Environment variables

- A project with `.env.schema` uses Varlock. The schema is the typed source of truth for every variable.
- To add a variable, declare it in `.env.schema` with `@type`, and mark a secret `@sensitive`. Then regenerate types with `varlock codegen` (usually `bun run prepare`).
- Validate the environment with `varlock load`. Scan for leaked secrets with `varlock scan`.
- Read values through the generated types or the process environment. Leave `.env` files to Varlock.
- Keep `.env` loading off in mise (`_.dotenv = false` in `mise.toml`) and Bun (`env = false` in `bunfig.toml`), so Varlock checks every value.
- To add Varlock to a project, follow `~/.agents/skills/varlock-setup/SKILL.md`.

## Execution style & Code Mode

- **Code Mode**: Use programmatic execution (`eval` with Bun/JS or Python in OMP, or compound scripts) for bulk inspections. Filter in memory and act in one or two calls.
- **Bulk gathering**: Retrieve status, diffs, logs, and branch state in a single pass instead of calling inspection tools one by one across multiple turns.
- **Single-flight VCS**: Run deterministic commit, push, PR, merge, and sync sequences in one command (`jj pr ... --land`) rather than stepping turn-by-turn.
- **Fail fast**: Start a multi-line shell script with `set -euo pipefail`. Without it, one failed step makes every later step fail too, and the real error drowns in the output.

## Version control

- **Commit intent**: Commands like `jj commit`, `git commit`, `push`, and `land` are VCS operations, not test requests. Execute them directly. Do not run full test suites or build targets (`just check`, `bun build`, `test`) unless explicitly requested. Run at most `hk check`. Chain deterministic VCS operations in one command (`jj pr ... --land` or compound `&&` pipelines) instead of calling one command per turn.
- Detect a `.jj` workspace before the first version-control operation.
- Use `jj` in a Jujutsu workspace. Start a new repository with `jj git init --colocate`.
- In a Git-only repository, colocate the main checkout with `jj git init --colocate` before a pull request or a parallel checkout, as the `jj` skill describes.
- A Git worktree stays on Git and `gh` until it lands, because JJ never initializes inside one. Colocate its main checkout afterward.
- In a Jujutsu workspace, map Git or GitHub steps to their JJ equivalents from the `jj` skill. Keep Git and `gh` for steps outside JJ.
- Read the diff before every commit. Use `type(scope): message`.
- Run `jj diff --stat` before `jj squash`. Pass explicit paths (`jj squash PATH...`) when another session or editor can write to the working copy.
- When merge conflicts resolve to one side, list each merged pull request the other side loses, and ask first.
- Use `gh` for GitHub when no host-specific GitHub tool applies.
- Open, update, or land a pull request from JJ with `jj pr` (`--land` merges and advances trunk), per the `jj` skill. Add `--wait` when the change must pass CI before it merges. Check `jj pr --help` first, because an older installed build lacks `-m`, `--land`, and `--wait`. The `pr` skill writes the body.
- Inspect diff shape first, then read path-scoped changes.
- Search history with merge diffs included: `jj log -r '::@ & files(PATH)'` or `git log -m -S TEXT`. Plain `git log -S` and `git log -- PATH` can miss a merge that dropped text.

## Human review evidence

1. Review the native diff. Use Hunk for a guided walkthrough; load its skill with `hunk skill path`.
2. Explain intent and point to important lines. Add before/after screenshots or actual CLI output when behavior changes.
3. Use `calldiff diff BASE TARGET` only when call relationships change. The wrapper pins `bunx calldiff@0.5.0`.
4. Give Git-reading tools commit hashes. Resolve JJ revisions with `jj log --no-graph -r REV -T commit_id`.
5. Keep views and evidence on the same revisions. Recheck hashes after edits; regenerate evidence when they differ.
6. Report executed checks and limitations. Empty call graphs do not establish correctness; preserve human review notes.
7. Use the `better-github-skill` skill with explicit PR numbers and `-R owner/repo` under JJ. Posting requires user authorization.

Calldiff needs network access on first use. The wrapper pins its CLI version; Bun resolves transitive dependencies into its cache.

## Git hooks

- **hk**: Run Git hooks and project linters through hk. Global configuration installs its hooks once for every repository, so `hk install` is already done.
- **Opt in**: A repository runs hooks once it has `hk.pkl` at its root. When a task sets up linting, formatters, or hooks, run `hk init`, review its steps, and commit `hk.pkl`. In a project with `mise.toml`, pin hk there with `mise use hk`.
- **Check**: `hk check` covers changed files; `hk check --all` covers the tree. `hk fix` applies fixes without staging them.
- **JJ**: `jj commit` runs no Git hooks. In a Jujutsu workspace, run `hk check` before `jj commit`.
- **Skip**: `HK=0` skips every hk hook for one command. Use it only when the user asks.
