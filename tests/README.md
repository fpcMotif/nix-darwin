# Tests

Lightweight test suite for this flake. Wired into `flake.nix` as
`checks.<system>` so `nix flake check` runs everything.

## Layout

```
tests/
|-- default.nix                              # entry point, builds the check set
|-- lib/
|   |-- assertions.nix                       # tiny assertTest / testSuite helpers
|   `-- zsh-module-eval.nix                  # evaluates modules/home/zsh.nix standalone for cheap toggles
|-- unit/
|   |-- mksystem-test.nix                    # lib/mkSystem.nix shape and current host contract
|   |-- overlay-test.nix                     # pkgs/default.nix overlay, attrs, metadata
|   |-- format-test.nix                      # formatter wiring and nixpkgs-fmt check
|   |-- skill-router-test.nix                # runs the tools/skill-router bun suite offline (spawn-seam gate)
|   |-- claude-settings-ownership-test.nix   # generated settings reconciler fixture
|   |-- claude-settings-ownership-test.sh    # temporary-home behavior checks
|   |-- adr-files-test.sh                    # docs/adr holds only .md files
|   |-- adr-numbers-test.sh                  # ADR number prefixes are present and unique
|   |-- doc-links-test.sh                    # relative links in maintained docs resolve
|   |-- doc-checks-fixtures-test.sh          # the three docs checks fail on broken fixtures
|   |-- build-workflow-test.sh               # CI builds every checks.<system> name, none by hand
|   |-- module-seams-test.nix                # doc-lock, workspace-backend, and zsh toggles without a host
|   `-- zsh-vi-mode-test.sh                  # martin.shell.viMode keymap contract in a sandboxed zsh
`-- integration/
    `-- configurations-eval-test.nix         # current darwin/nixos configs and host wiring
```

## Running locally

```bash
# Every checks.aarch64-darwin attribute plus the darwin system build
just check

# All checks for the current system
nix flake check --print-build-logs

# A single check
nix build .#checks.aarch64-darwin.unit-mksystem --no-link
nix build .#checks.aarch64-darwin.unit-overlay --no-link
nix build .#checks.aarch64-darwin.unit-format --no-link
nix build .#checks.aarch64-darwin.unit-auto-update --no-link
nix build .#checks.aarch64-darwin.unit-agent-guides --no-link
nix build .#checks.aarch64-darwin.unit-skill-router --no-link
nix build .#checks.aarch64-darwin.unit-skill-hygiene --no-link
nix build .#checks.aarch64-darwin.unit-claude-settings-ownership --no-link
nix build .#checks.aarch64-darwin.integration-configurations-eval --no-link
nix build .#checks.aarch64-darwin.smoke-build-oh-my-pi --no-link
nix build .#checks.aarch64-darwin.smoke-build-toolchain --no-link

# List available checks for a system
nix eval --json '.#checks.aarch64-darwin' --apply 'builtins.attrNames'
```

Replace `aarch64-darwin` with `x86_64-linux` on Linux hosts.

## What each test does

| Test                                | What it validates |
|-------------------------------------|-------------------|
| `smoke`                             | Test infrastructure itself builds. |
| `smoke-build-oh-my-pi`              | Darwin-only Oh My Pi package exposes an executable `omp` wrapper and skips on Linux. |
| `smoke-build-agent-trace`           | `tools/agent-trace/go` compiles and exposes an executable `agent-trace`. |
| `smoke-build-iets`                  | Darwin-only iets builds with `pkgs/iets/host-system.patch` applied and exposes the classic `nix` name. Fails when a pin bump breaks the patch. Skips on Linux. |
| `smoke-build-toolchain`             | Required Prek, Oxlint/Oxfmt, Tsgolint, Tsgo, Uv, and Ruff commands exist, plus the shipped canary Bun (and its `bunx` symlink) on Darwin. |
| `unit-auto-update`                  | Colored update summaries and the ownership-safe archived auto-switch source. |
| `unit-zsh-vi-mode`                  | Loads the rendered zshrc (home-manager section order emulated) in a sandboxed zsh and asserts the post-load keymap tables: atuin ^R and fzf ^T/alt-c widgets in BOTH viins and vicmd, prefix-history Up/Down, fn-Delete/Home/End/PageUp/PageDown/Shift-Tab, the keepEmacsKeys set in viins, v -> edit-command-line in vicmd, plugin widgets present, autosuggestions still wired. The regression gate for "enabling vi mode ate fzf ^R" (#328). |
| `unit-mksystem`                     | `lib/mkSystem.nix` shape plus current user, host platform, Home Manager, host module, and common package wiring. |
| `unit-overlay`                      | `pkgs/default.nix` is a valid overlay and exposes the expected `pkgs.martin.*` attributes, descriptions, and CLI main programs. Darwin-only package evaluation is skipped on Linux. |
| `unit-format`                       | `formatter.<system>` is configured as `nixpkgs-fmt`, evaluates, and all flake Nix files are formatted. |
| `unit-agent-guides`                 | Checks every catalog host's rendered guides for required sections and tools, banned terms, model ids, and complete cross-guide pointers. Each startup guide has one generated Guides section and one Search rules section, and no host adapter restates their lines. |
| `unit-adr-files`                    | `docs/adr/` holds only `.md` files, so no rendered page or export sits beside an ADR as a second copy. |
| `unit-adr-numbers`                  | Every ADR name starts with a four-digit number, and no two ADRs share one. |
| `unit-doc-links`                    | Relative links and images in `docs/**/*.md`, `AGENTS.md`, and `GLOSSARY.md` resolve to existing paths. Skips URLs, anchors, fenced blocks, and inline code. |
| `unit-doc-checks-fixtures`          | The three docs checks pass a clean fixture tree and fail broken ones, naming the offending file. |
| `unit-build-workflow`               | Both `build.yml` check jobs read the `checks.<system>` names with `builtins.attrNames` and build them all. The workflow names no check by hand. |
| `unit-claude-settings-ownership`          | Runs the production jq reconciler in temporary homes; checks own/default/add semantics, safe stale-key cleanup, dry-run immutability, and byte-identical no-ops. |
| `unit-cleanup-legacy-dotfiles`      | Darwin-only: runs host "f"'s `cleanupLegacyDotfiles` activation text in a fixture home. A symlink into `/nix/store` survives. The activation removes a hand-placed file and a non-store symlink. It still prunes a per-project skill link. |
| `unit-ai-model-routing`             | One semantic job policy renders OMP, Pi, Codex, Crush, and Zed adapters. Search and check use Sol; general and plan use Astra and fall back to economy, which uses Luna. GPT-5 ids are rejected. |
| `unit-atuin-port-hook`              | Exercises the atuin-port-hook bridge for agy, droid, cursor, and crush hook payloads without leaking into human history. |
| `unit-skill-router`                 | Runs the `tools/skill-router` bun suite (`test/subprocess-gating.test.ts`) offline inside the Nix sandbox. Checks that `discover` and `load` route `git rev-parse` and file reads through injected seams (ADR-0007) while the bundled `bunfig.toml` preload (`SKILL_ROUTER_NO_REAL_SPAWN`) fails any un-injected spawn offline. Uses the shipped canary Bun on Darwin, stock `pkgs.bun` on Linux. |
| `unit-skill-hygiene`                | Cross-source drift checks for the agent-skill curation lists: every exclusion term still names a live skill in the pinned `mattpocock-skills` buckets, no vendored fork under `modules/home/skills/` shadows a promoted upstream id, and every personal skill dir appears in `placement.nix`. It reads upstream ids from `modules/home/skill-bundle/mattpocock.nix`. Pure `readDir` with no IFD, so it evaluates the Linux hosts from Darwin. |
| `unit-module-seams`                 | Evaluates the doc-lock and workspace-backend modules through the agent-surface seam, and the zsh vi-mode, search, and optional shell modules through the zsh seam, with no host. |
| `unit-pstack-hygiene`               | Every pstack id `claude.nix` installs exists upstream, no foreign spelling survives the transform, and `poteto-mode` keeps its required rewrites. |
| `unit-pstack-commands`              | Every inline code span and shell block in the installed pstack skills passes the Claude shell guard, so no skill tells an agent to run a denied command. |
| `unit-pstack-playbooks`             | Validates Nix-managed `.agents/playbooks/` extensions against `poteto-mode` bundled playbooks and rejects stale anchors. |
| `unit-justfile`                     | The `_daemon` probe uses one working socket check for both the repair and its verification, the recipes survive a wiped `/run`, and the check names come from the flake. |
| `unit-rolling-pins`                 | Every pin at a URL without a version has a hash-driven updater, and no `rolling_pins` entry is left for a package that moved to a versioned URL. |
| `unit-git-merge-pkgnix`             | Runs `scripts/git-merge-pkgnix.sh` on colliding pins for semver ordering, hash pairing, and build-metadata ties. Unparsable versions leave conflict markers. |
| `unit-shell-guard`                  | Runs the shell-guard hook against its deny and allow cases. |
| `unit-search-guard`                 | Runs the search-guard hook against its uncapped-search, umbrella-root, and long-file-read cases. |
| `unit-agy-guard`                    | The Antigravity shell guard applies the Claude shell-guard rules to agent shell commands. |
| `unit-browser-file-guard`           | The browser file guard hook blocks `file://` URLs sent to the built-in browser pane and passes other URLs. |
| `unit-vesalius-language-guard`      | The Vesalius language guard hook blocks `outline` and `usages` on Zig, Rust, Go, and C files and passes TypeScript, Swift, and symbol targets. |
| `unit-pr-body-guard`                | The PR body guard hook blocks `jj pr` and `gh pr create` or `edit` when the body lacks the `pr` skill's Summary, Evidence, and Merge Danger headings. |
| `unit-context-handoff`              | The context-handoff hook passes the previous transcript path to the next session. |
| `unit-shell-routing`                | The shell-routing hook adds the shell routes as session-start context, and CLAUDE.md does not repeat them. |
| `unit-recall`                       | `recall` reads earlier agent sessions for the current folder. |
| `unit-agent-checkout`               | `agent-checkout` makes a fresh JJ workspace or Git worktree for a host agent, lands its commits under `@`, and removes it. |
| `unit-doc-lock`                     | `doc-lock` blocks an agent's new comments at commit for Claude Code, Codex, pi, and omp, and passes a human commit or a granted session. |
| `unit-doc-lock-extension`           | The pi doc-lock extension blocks a comment edit, a hashline comment, and a Markdown write, names the comment in its reason, and blocks when the checker cannot start. |
| `unit-comment-lint`                 | Runs the comment-lint fixtures, then lints the comments in every flake `.nix` file. |
| `unit-jj-pr`                        | Drives `jj pr` against a stub `gh` and a bare remote: open, stack, update, retarget, path-limited commits, and `--land` keeping edits in `@`. |
| `unit-workspace-backend-lifecycle`  | Drives `wt` and `djo` through create, switch, list, remove, hooks, and a backend switch in disposable repositories, with host "f"'s shipped config. |
| `unit-tests-readme`                 | This table names every registered check, and no check that is not registered. |
| `integration-configurations-eval`   | The flake's Darwin/NixOS configs evaluate and keep expected user, host, pure-Nix dotfile, activation dry-run, required/forbidden toolchain, and agent-skills settings, including one Claude settings reconciliation activation. Every catalog guide is installed and archived on each system, Skill visibility matches the Claude and Codex off settings, and every guide pointer resolves for its reader. The Skill bundle keeps every plugin-provided skill and turns it off for Claude only, no mattpocock skill is an explicit skill, and no `mp-in-progress` source exists. |
| `integration-home-linux-purity`     | Linux-only. The Linux homes carry no Darwin-only path or tool in their generated config, activation, or string surfaces. Skips on Darwin. |
| `integration-darwin-settings`       | Darwin-only. Exact-value assertions for every `system.defaults` key plus sudo Touch ID, firewall, pmset power management, the skhd-stays-disabled guard (BetterMouse tap conflict), and the Gatekeeper guard; font-bundle membership + count; Rime/Squirrel agent wiring, plus the guards that BetterMouse and BetterDisplay stay GUI-managed. No-op skip on Linux. |

Real-machine verification (Tier 2) lives outside the Nix checks in
`scripts/verify-macos-settings.sh` (run via `just verify-macos`) and
`scripts/verify-agent-skills.sh` (run via `just verify-skills`, which reads the
`~/.config/agent-skills/manifest.json` that `modules/home/claude.nix` emits on
every switch, so it never restates the curation lists); the deferred
VM tier (Tier 3) is designed in `docs/design/darwin-activation-vm-harness.md`.
The overall strategy is recorded in
`docs/adr/0004-macos-settings-testing-strategy.md`.

## CI

`.github/workflows/build.yml` does not run `nix flake check`. Two jobs build
the checks:

- `flake-check` on `ubuntu-latest` builds every `checks.x86_64-linux` attribute.
- `darwin` on `macos-14` builds every `checks.aarch64-darwin` attribute.

Each job reads the names with `builtins.attrNames`, as `just check` does. A
check added to `tests/default.nix` therefore runs in CI with no workflow edit.
`unit-build-workflow` fails if `build.yml` names an individual check.
Platform-specific checks skip themselves off-platform, so both jobs build the
same names.

After its checks, the `darwin` job builds the dev shell and runs the
source-build guard. Then it builds `darwinConfigurations.f`. The `nixos` and
`nixos-aarch64` jobs build the NixOS hosts. They and `darwin` start once
`flake-check` passes.

`unit-skill-router` runs in both jobs, so the `tools/skill-router` bun suite
runs on both runners. It uses the canary Bun on macOS and stock `pkgs.bun` on
Linux. It is the only automated gate on the spawn seam. Run it locally with
`just test-router`.
