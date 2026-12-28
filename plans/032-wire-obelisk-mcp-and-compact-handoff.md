# Plan 032: Wire warm `obelisk --mcp` across all agent harnesses and emit Obelisk compaction anchors

> **Executor instructions**: Follow this plan step by step. Run every
> verification command and confirm the expected result before moving to the
> next step. If anything in the "STOP conditions" section occurs, stop and
> report. Do not improvise. When done, update the status row for this plan
> in `plans/README.md`, unless a reviewer dispatched you and told you they
> maintain the index.
>
> **Drift check (run first)**: `git diff --stat 236d121c..HEAD -- modules/home/obelisk.nix modules/home/agent-surface.nix modules/home/antigravity/default.nix modules/home/claude.nix modules/home/agent-instructions.nix modules/home/agent-instructions/codex/config.toml modules/home/history/guide.md pkgs/claude-hooks/hooks.c modules/home/claude/hooks/context-handoff-test.sh`
> Note: if `modules/home/claude.nix` or `pkgs/claude-hooks/hooks.c` changed on
> `main` after `236d121c` (for example from pending hook tests), locate the
> cited functions and blocks by name (`codeSearchMcpServers`, `registerMcp`,
> `run_context_handoff`) and compare their bodies against "Current state". Any
> conflicting semantic change is a STOP condition.

## Status

- **Priority**: P1
- **Effort**: M
- **Risk**: LOW
- **Depends on**: `/Users/martinfan/devv/obelisk/plans/001`..`003` landed and `nix flake update obelisk`
- **Category**: direction
- **Planned at**: commit `236d121c`, 2026-12-26

## At a glance

Today each Agent harness reaches session history differently: startup guides pipe raw `atuin threads show --style ndjson` through `bjq`, Claude `context-handoff` injects only a raw JSONL path on compaction, Codex writes siloed `~/.codex/memories`, and `agy` has neither Obelisk MCP nor a compaction anchor. This plan registers the warm `obelisk --mcp` server once across `pi`, `omp`, `agy`, `claude`, and `codex`, disables Codex siloed auto-memory, updates `context-handoff` across Claude and Codex to emit an Obelisk `session_id` and `stateKey` anchor, and routes agent history queries in `modules/home/history/guide.md` to Obelisk while keeping Atuin for shell history and live capture. Existing `fff`, `codedb`, `vesalius`, and `code` MCP definitions stay intact.

## Why this matters

One warm `obelisk --mcp` process per host eliminates 1.44 s cold CLI scans and `/tmp` heredoc scripts blocked by `shell-guard`. Staging query hits in `state` inside Obelisk RAM works identically inside `pi` `codemode`, `omp` `eval`, `claude` `REPL`, `codex`, and `agy`, while keeping 50k-token raw transcripts out of root context windows.

## Current state

- `modules/home/agent-surface.nix:103-128` defines `codeSearchMcpServers` consumed by `modules/home/pi.nix:38,42` (`.pi/agent/mcp.json` and `.omp/agent/mcp.json`) and `modules/home/antigravity/default.nix:10-26` (`mcpSeed`):
  ```nix
  codeSearchMcpServers =
    let
      homeDir = config.home.homeDirectory or "";
      hasVesalius = lib.meta.availableOn pkgs.stdenv.hostPlatform pkgs.martin.vesalius-bin;
    in
    {
      fff = { ... };
      codedb = { ... };
    } // lib.optionalAttrs hasVesalius {
      vesalius = { ... };
    };
  ```
- `modules/home/antigravity/default.nix:10-26` maps `sharedMcp` into `mcpSeed` with `eager` tool lists.
- `modules/home/claude.nix:940-946` registers user-scope MCP servers via `registerMcp`:
  ```nix
  registerMcp fff '{"type":"stdio","command":"${pkgs.martin.fff-mcp}/bin/fff-mcp","args":[],"alwaysLoad":true}'
  ```
- `modules/home/agent-instructions/codex/config.toml:32-40` and `348-405`:
  - Line 32 currently sets `memories = true` (writing siloed `~/.codex/memories/MEMORY.md`).
  - Lines 348-405 register `[mcp_servers.fff]` and `[mcp_servers.codedb]`.
- `pkgs/claude-hooks/hooks.c:322-343` implements `run_context_handoff`:
  ```c
  static int run_context_handoff(const JVal *root, const char *mode) {
    if (!root || !mode || strcmp(mode, "resume") != 0) return 0;
    const char *src = jobj_str(root, "source");
    if (!src || strcmp(src, "compact") != 0) return 0;
    const char *transcript = jobj_str(root, "transcript_path");
    ...
    buf_printf(
        &ctx,
        "Compaction summarized earlier turns; the full JSONL transcript remains at %s if you need an exact prior string or decision.",
        transcript);
  ```
- `modules/home/history/guide.md:1-6` (a startup guide section, requires `doc-lock` open when edited):
  ```markdown
  ## History

  - **Folder decisions**: Run `atuin threads list --workspace "$PWD" --exclude-subagents --limit 3` before continuing folder work. Past corrections bind. Read a thread's user prompts with `atuin threads show ID --style ndjson | bjq -r 'select(.role=="user") | .content[]? | .text? // empty'`, because plain `show` prints every message.
  ```
- Repo constraints to honor:
  - `doc-lock`: editing `modules/home/history/guide.md` touches Markdown, so ensure the operator prompt grants docs work (or set `DOC_LOCK_OFF=1` only if explicitly authorized). Never add or modify `#` comments in `.nix` files outside docs work (`hk check` runs `doc-lock lint` on `*.nix`).
  - `tests/unit/agent-guides-test.nix:97-105` bans model names (`gpt-`, `Gemini`, `Astra`, `Sol`, `Terra`, `Luna`) and `gemini` inside rendered agent guides! Never write the word `gemini` or any model name inside `modules/home/history/guide.md`!

## Commands you will need

| Purpose | Command | Expected on success |
| --- | --- | --- |
| Update Obelisk flake input | `nix flake update obelisk` | updates `flake.lock` |
| Lint and format gates | `hk check` | 4/4 passed (`nix-format`, `nix-statix`, `nix-deadnix`, `comment-lint`) |
| Rebuild C hooks + tests | `nix build --no-link '.#checks.aarch64-darwin.unit-context-handoff' '.#checks.aarch64-darwin.unit-agent-guides' '.#checks.aarch64-darwin.unit-module-seams' '.#checks.aarch64-darwin.unit-claude-settings-ownership' '.#checks.aarch64-darwin.integration-configurations-eval'` | exit 0 |

## Scope

**In scope**:
- `flake.lock` (via `nix flake update obelisk`)
- `modules/home/obelisk.nix`
- `modules/home/agent-surface.nix`
- `modules/home/antigravity/default.nix`
- `modules/home/claude.nix`
- `modules/home/agent-instructions.nix`
- `modules/home/agent-instructions/codex/config.toml`
- `modules/home/history/guide.md`
- `pkgs/claude-hooks/hooks.c`
- `modules/home/claude/hooks/context-handoff-test.sh`
- `tests/integration/configurations-eval/darwin.nix`

**Out of scope**:
- `modules/home/shell/atuin.nix` (keep Atuin daemon and hook capture unchanged)
- Deleting existing user files under `~/.codex/memories` on disk (simply set `memories = false` in Codex defaults)

## JJ workflow

- Start in a clean JJ workspace off `main`: `jj workspace add --name wire-obelisk-mcp --revision main ../nix-config.wire-obelisk-mcp`.
- Verify all checks, then land with `jj pr wire-obelisk-mcp -m "feat(agents): wire warm obelisk MCP and compaction anchors" -F <pr-body.md> --land` using the `pr` skill template.

## Steps

### Step 1: Bump `obelisk` flake input and verify `--mcp` is present

Run `nix flake update obelisk` and verify the built `obelisk` binary supports `--mcp` and `--eval`.

**Verify**: `nix build --no-link '.#darwinConfigurations.f.config.home-manager.users.martinfan.home.path'` and check `obelisk --help` lists `--mcp` and `--eval`.

### Step 2: Register `obelisk` MCP across `agent-surface.nix`, `antigravity/default.nix`, `claude.nix`, and `codex/config.toml`

1. In `modules/home/agent-surface.nix` (`codeSearchMcpServers`, pass `inputs` into `agent-surface.nix` module args):
   - Resolve `obeliskCli = inputs.obelisk.packages.${pkgs.stdenv.hostPlatform.system}.cli or null;`.
   - When `obeliskCli != null`, add attribute `obelisk` to `codeSearchMcpServers`:
     ```nix
     obelisk = {
       command = "${obeliskCli}/bin/obelisk";
       args = [ "--mcp" ];
       description = "Stateful CodeAct session-history and memory retrieval (query, attune).";
     };
     ```
     (This automatically wires `.pi/agent/mcp.json` and `.omp/agent/mcp.json` via `modules/home/pi.nix`!)
2. In `modules/home/antigravity/default.nix`:
   - Add `lib.optionalAttrs (sharedMcp ? obelisk)` to `mcpSeed`:
     ```nix
     obelisk = stripDesc sharedMcp.obelisk // {
       tools = eager [ "query" ];
     };
     ```
3. In `modules/home/claude.nix` (`claudeMcp` activation):
   - When `obeliskCli != null`, add:
     ```nix
     registerMcp obelisk '{"type":"stdio","command":"${obeliskCli}/bin/obelisk","args":["--mcp"],"alwaysLoad":true}'
     ```
4. In `modules/home/agent-instructions/codex/config.toml`:
   - Change `memories = true` to `memories = false` so Codex stops writing siloed `~/.codex/memories`.
   - Add:
     ```toml
     [mcp_servers.obelisk]
     command = "/etc/profiles/per-user/martinfan/bin/obelisk"
     args = ["--mcp"]
     ```

**Verify**: `hk check` -> 4/4 checks pass.

### Step 3: Upgrade `run_context_handoff` in `pkgs/claude-hooks/hooks.c` and wire Codex `compact`

1. In `pkgs/claude-hooks/hooks.c` (`run_context_handoff`, lines 322-343):
   - Read optional `session_id` from `jobj_str(root, "session_id")` (or derive basename stem of `transcript_path` without `.jsonl`).
   - Emit concise recovery guidance naming both the Obelisk `session_id` / `stateKey` (`mcp__obelisk__query` with `messages({ sessionId, limit: 20 })`) and `transcript_path` fallback.
   - Support `--codex` flag if Codex `SessionStart` expects plain or hookSpecificOutput JSON (match `run_shell_routing(root, codex_mode)` right next to it in `hooks.c`!).
2. In `modules/home/agent-instructions.nix` (`codexRequirements`):
   - Add a `SessionStart` hook with `matcher = "^compact$"` invoking `${pkgs.martin.claude-hooks}/bin/context-handoff --codex resume`.
3. Update `modules/home/claude/hooks/context-handoff-test.sh` to assert the emitted `additionalContext` includes `sessionId` / `obelisk` alongside `transcript_path`, plus the `--codex` compact case.

**Verify**: `nix build --no-link '.#checks.aarch64-darwin.unit-context-handoff'` -> exits 0.

### Step 4: Route folder-decision recall in `modules/home/history/guide.md` to Obelisk

Update `modules/home/history/guide.md` (keeping zero banned terms from `tests/unit/agent-guides-test.nix` such as `gemini` or model names!):
- Point **Folder decisions** and **Tool calls or unknown folder** to `mcp__obelisk__query` (`sessions({ projectPath: "$PWD", limit: 3 })` and `messages(...)` staged in `state`, with `obelisk --eval` CLI fallback and `atuin threads` fallback if unindexed).
- Keep **Past commands** on `atuin search -c "$PWD"` for exact shell flags, exit codes, and durations.

**Verify**: `nix build --no-link '.#checks.aarch64-darwin.unit-agent-guides' '.#checks.aarch64-darwin.unit-module-seams' '.#checks.aarch64-darwin.unit-claude-settings-ownership' '.#checks.aarch64-darwin.integration-configurations-eval'` -> exits 0.

### Step 5: Add Darwin eval assertion for universal Obelisk MCP registration

In `tests/integration/configurations-eval/darwin.nix`, add an `assertTest "darwin-obelisk-mcp-wired"` checking that `[mcp_servers.obelisk]` is in `darwinConfig.environment.etc."codex/config.toml".text`, `memories = false` is set, and `"obelisk"` appears in `.pi/agent/mcp.json`, `.omp/agent/mcp.json`, `antigravityMcp`, and `claudeMcp`.

**Verify**: `hk check && nix build --no-link '.#checks.aarch64-darwin.integration-configurations-eval'` -> exits 0.

## Test plan

- `modules/home/claude/hooks/context-handoff-test.sh` (`unit-context-handoff`) covering `clear`, `startup`, `compact` (Claude and `--codex`), and deleted transcript paths.
- `tests/unit/agent-guides-test.nix` (`unit-agent-guides`) verifying `history/guide.md` passes banned-word, section-uniqueness, and length gates across every host adapter.
- `tests/integration/configurations-eval/darwin.nix` (`darwin-obelisk-mcp-wired`) verifying all 5 Agent harnesses receive the exact same `obelisk --mcp` command.

## Done criteria

- [ ] `hk check` exits 0 (`nix-format`, `nix-statix`, `nix-deadnix`, `comment-lint`)
- [ ] `nix build --no-link '.#checks.aarch64-darwin.{unit-context-handoff,unit-agent-guides,unit-module-seams,unit-claude-settings-ownership,unit-doc-links,integration-configurations-eval}'` exits 0
- [ ] `plans/README.md` status row for `032` updated to `DONE`

## STOP conditions

- `inputs.obelisk` in `flake.lock` has not yet been updated to a commit containing `obelisk --mcp` (Plans 001-003 in `/Users/martinfan/devv/obelisk` must land first).
- `unit-agent-guides` fails on a banned term in `modules/home/history/guide.md` (check `bannedTerms` and `noModelCache` in `tests/unit/agent-guides-test.nix:97-105`).
- `doc-lock` blocks editing `modules/home/history/guide.md` because the executing session was not granted docs work; stop and ask the user to include "update history guide docs" in the prompt.

## Maintenance notes

- Do not pass `GEMINI_API_KEY` or `TYPESAFE_API_KEY` literals inside Nix store MCP JSON definitions (Nix store files are world-readable!). Let `obelisk --mcp` inherit keys from the user's runtime environment or Varlock-loaded user session environment when present.
