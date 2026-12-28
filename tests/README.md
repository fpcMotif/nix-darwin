# Tests

`just check` builds every check; `just check-one NAME` builds one. CI builds
every name in `tests/default.nix` with no workflow edit. `mise run ci` runs the
first two CI steps on this machine: arbitre on the workflows, then every check.

## What each test does

| Test                                | What it validates |
|-------------------------------------|-------------------|
| `smoke`                             | Test infrastructure itself builds. |
| `smoke-build-oh-my-pi`              | Darwin-only Oh My Pi package exposes an executable `omp` wrapper and skips on Linux. |
| `smoke-build-agent-trace`           | `tools/agent-trace/go` compiles and exposes an executable `agent-trace`. |
| `smoke-build-iets`                  | Darwin-only iets builds with `pkgs/iets/host-system.patch` applied and exposes the classic `nix` name. Fails when a pin bump breaks the patch. Skips on Linux. |
| `smoke-build-toolchain`             | Required `zig`, `typescript`, `uv-bin`, and `ruff` commands exist, plus the shipped canary `bun` (and `bunx` symlink) on Darwin. |
| `unit-auto-update`                  | Colored update summaries and the ownership-safe archived auto-switch source. |
| `unit-zsh-vi-mode`                  | Loads the rendered zshrc (home-manager section order emulated) in a sandboxed zsh and asserts the post-load keymap tables: atuin ^R and fzf ^T/alt-c widgets in BOTH viins and vicmd, prefix-history Up/Down, fn-Delete/Home/End/PageUp/PageDown/Shift-Tab, the keepEmacsKeys set in viins, v -> edit-command-line in vicmd, plugin widgets present, autosuggestions still wired. The regression gate for "enabling vi mode ate fzf ^R" (#328). |
| `unit-mksystem`                     | `lib/mkSystem.nix` shape plus current user, host platform, Home Manager, host module, and common package wiring. |
| `unit-overlay`                      | `pkgs/default.nix` is a valid overlay and exposes the expected `pkgs.martin.*` attributes, descriptions, and CLI main programs. Darwin-only package evaluation is skipped on Linux. |
| `unit-format`                       | `formatter.<system>` is configured as `nixpkgs-fmt`, evaluates, and all flake Nix files are formatted. |
| `unit-agent-guides`                 | Checks every catalog host's rendered guides for required sections and tools, banned terms, model ids, and complete cross-guide pointers. Each startup guide has one generated Guides section and one Search rules section, and no host adapter restates their lines. |
| `unit-adr-files`                    | `docs/adr/` holds only `.md` files, so no rendered page or export sits beside an ADR as a second copy. |
| `unit-adr-numbers`                  | Every ADR name starts with a four-digit number, and no two ADRs share one. |
| `unit-doc-links`                    | Relative links and images in `docs/**/*.md`, `AGENTS.md`, and `GLOSSARY.md` resolve to existing paths. Skips URLs, anchors, fenced blocks, and inline code. |
| `unit-doc-recipes`                  | Every `` `just NAME` `` in the maintained docs and agent guides names a recipe the justfile defines, and every `scripts/*.sh` or `scripts/*.py` path they name exists. |
| `unit-nix-lint-rules`               | Runs `statix`, `deadnix`, and regex bans (`<nixpkgs>`, `builtins.fetch*`, `mkIf true`, `optional true`, `with lib;`, scoped `import nixpkgs`) across `.nix` files outside `references/`. |
| `unit-doc-checks-fixtures`          | The three docs checks pass a clean fixture tree and fail broken ones, naming the offending file. |
| `unit-build-workflow`               | Both `build.yml` check jobs run `mise run checks`, which reads the `checks.<system>` names with `builtins.attrNames` and builds them all. The workflow names no check by hand, and `mise.toml` and `pkgs/arbitre-bin.nix` pin the same arbitre. |
| `unit-claude-settings-ownership`          | Runs the production jq reconciler in temporary homes; checks own/default/add semantics, safe stale-key cleanup, dry-run immutability, and byte-identical no-ops. |
| `unit-cleanup-legacy-dotfiles`      | Darwin-only: runs host "f"'s `cleanupLegacyDotfiles` activation text in a fixture home. A symlink into `/nix/store` survives. The activation removes a hand-placed file and a non-store symlink. It still prunes a per-project skill link. |
| `unit-atuin-port-hook`              | Exercises the atuin-port-hook bridge for agy, droid, cursor, and crush hook payloads without leaking into human history. |
| `unit-skill-router`                 | Runs the full `tools/skill-router` `bun test` suite offline inside the Nix sandbox via injected seams (ADR-0007) and `bunfig.toml` spawn gating (`SKILL_ROUTER_NO_REAL_SPAWN`). |
| `unit-skill-drift`                  | Cross-source drift checks for the agent-skill curation lists: every exclusion term still names a live skill in the pinned `mattpocock-skills` buckets, no vendored fork under `modules/home/skills/` shadows a promoted upstream id, and every personal skill dir appears in `skills/hosts.nix`. It reads upstream ids from `modules/home/skill-bundle/mattpocock.nix`. Pure `readDir` with no IFD, so it evaluates the Linux hosts from Darwin. |
| `unit-module-seams`                 | Evaluates the doc-lock and workspace-backend modules through the agent-surface seam, and the zsh vi-mode, search, and optional shell modules through the zsh seam, with no host. |
| `unit-pstack-drift`                 | Every pstack id `claude.nix` installs exists upstream, no foreign spelling survives the transform, and `poteto-mode` keeps its required rewrites. |
| `unit-pstack-commands`              | Every inline code span and shell block in the installed pstack skills passes the Claude shell guard, so no skill tells an agent to run a denied command. |
| `unit-pstack-playbooks`             | Validates Nix-managed `.agents/playbooks/` extensions against `poteto-mode` bundled playbooks and rejects stale anchors. |
| `unit-justfile`                     | The `_daemon` probe uses one working socket check for both the repair and its verification, the recipes survive a wiped `/run`, and the check names come from the flake. |
| `unit-rolling-pins`                 | Every pin at a URL without a version has a hash-driven updater, and no `rolling_pins` entry is left for a package that moved to a versioned URL. |
| `unit-git-merge-pkgnix`             | Runs `scripts/git-merge-pkgnix.sh` on colliding pins for semver ordering, hash pairing, and build-metadata ties. Unparsable versions leave conflict markers. |
| `unit-shell-guard`                  | Runs the shell-guard hook against its deny and allow cases. |
| `unit-search-guard`                 | Runs the search-guard hook against its uncapped-search, umbrella-root, and long-file-read cases. |
| `unit-agy-guard`                    | The Antigravity shell guard applies the Claude shell-guard rules to agent shell commands. |
| `unit-browser-file-guard`           | The browser file guard hook blocks `file://` URLs sent to the built-in browser pane and passes other URLs. |
| `unit-repl-cap`                     | The REPL cap hook shortens script results over 20,000 characters in total, saves the text it received to a file, and passes other tools through. |
| `unit-repl-guard`                   | The REPL guard hook denies `.cwd()`, `cd`, and a top-level `z` in REPL shell strings, and passes tool directory flags and subshells. |
| `unit-task-sweep`                   | The task sweep hook blocks a stop once while shell tasks still run, names each new one, and asks again after 30 minutes. Subagents and finished tasks pass. |
| `unit-pr-body-guard`                | The PR body guard hook blocks `jj pr` and `gh pr create` or `edit` when the body lacks the `pr` skill's Summary, Evidence, and Merge Danger headings. |
| `unit-statusline`                   | The statusline prints the git branch, context bar, and cost, and gives git's own name for detached, ambiguous, and worktree checkouts. |
| `unit-context-handoff`              | The context-handoff hook passes the previous transcript path to the next session. |
| `unit-shell-routing`                | The shell-routing hook adds the shell routes as session-start context, and CLAUDE.md does not repeat them. |
| `unit-agent-checkout`               | `agent-checkout` makes a fresh JJ workspace or Git worktree for a host agent, lands its commits under `@`, and removes it. |
| `unit-worktrunk-marker`             | `worktrunk-marker` sets Worktrunk markers only on active Git branches and skips `wt` in `.jj` repos and non-git folders with empty stdout. |
| `unit-fast-home-files`              | The C `home-files-builder` produces the same `home-manager-files` tree as Home Manager's own bash builder: same paths, types, modes, link targets, and file contents. |
| `unit-doc-lock`                     | `doc-lock` blocks an agent's new comments at commit for Claude Code, Codex, pi, and omp, and passes a human commit or a granted session. |
| `unit-doc-lock-extension`           | The pi doc-lock extension blocks a comment edit, a hashline comment, and a Markdown write, names the comment in its reason, and blocks when the checker cannot start. |
| `unit-signpost`                     | The C `signpost` binary, run against a local mock of the Gemini endpoint, keeps at most three skills over the threshold, adds a search hint only when code is needed, names Vesalius in TS/Swift repos and CodeDB elsewhere, sorts skills as `localeCompare` does, rounds as `toFixed` does, and stays silent for slash commands, short prompts, a missing key, or an API error. |
| `unit-swarm-run`                    | Exercises `swarm-run` `dag`, `--resume`, `fanout` schema validation/retries, artifact completeness enforcement, and `bench` speedup inside the Nix sandbox. |
| `unit-comment-lint`                 | Runs the comment-lint fixtures, then lints the comments in every flake `.nix` file. |
| `unit-gh-repo-facts`                | Drives `gh-repo-facts` against a stub `gh`: missing repos, disabled issues, read retries, and branch creation after lost replies. |
| `unit-jj-pr`                        | Drives `jj pr` against a stub `gh` and a bare remote: open, stack, update, retarget, path-limited commits, and `--land` keeping edits in `@`. |
| `unit-workspace-backend-lifecycle`  | Drives `wt` and `djo` through create, switch, list, remove, hooks, and a backend switch in disposable repositories, with host "f"'s shipped config. |
| `unit-tests-readme`                 | This table names every registered check, and no check that is not registered. |
| `integration-configurations-eval`   | The flake's Darwin/NixOS configs evaluate and keep expected user, host, pure-Nix dotfile, activation dry-run, required/forbidden toolchain, and agent-skills settings, including one Claude settings reconciliation activation. Every catalog guide is installed and archived on each system, Skill visibility matches the Claude and Codex off settings, and every guide pointer resolves for its reader. The Skill bundle keeps every plugin-provided skill and turns it off for Claude only, no mattpocock skill is an explicit skill, and no `mp-in-progress` source exists. |
| `integration-home-linux-purity`     | Linux-only. The Linux homes carry no Darwin-only path or tool in their generated config, activation, or string surfaces. Skips on Darwin. |
| `integration-darwin-settings`       | Darwin-only. Exact-value assertions for every `system.defaults` key plus sudo Touch ID, firewall, pmset power management, the skhd-stays-disabled guard (BetterMouse tap conflict), and the Gatekeeper guard; font-bundle membership + count; Rime/Squirrel agent wiring, plus the guards that BetterMouse and BetterDisplay stay GUI-managed. No-op skip on Linux. |

Real-machine verification (Tier 2) lives outside Nix checks in `scripts/verify-macos-settings.sh` (`just verify-macos`) and `scripts/verify-agent-skills.sh` (`just verify-skills`). See `docs/adr/0004-macos-settings-testing-strategy.md`.
