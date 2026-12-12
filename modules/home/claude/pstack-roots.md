# Where a pstack role binds, per harness root

`skill-placement.nix` links skills into every root below, but a role from
`pstackModelRoles` binds only where something reads a model sheet. The pstack
plugin is off (`pstack@cursor-plugins: false` in `~/.claude/settings.json`), and
with it every `SessionStart` hook that would inject a sheet on Copilot, MiniMax,
Codex or Antigravity. So a root binds only when its own
`poteto-mode/references/<runtime>-tools.md` tells the agent to read the sheet
itself.

| Root | Sheet | Roles that bind |
|---|---|---|
| `~/.claude` | generated, aliases + tiers | all ten |
| `~/.pi/agent` | generated, aliases + tiers | all ten; Pi resolves each alias for the session's provider |
| `~/.config/opencode` | generated, tiers only | none as a model choice; all ten as tier intent |
| `~/.gemini/config` | none, by design | none |
| `~/.omp/agent` | none, by design | none |
| `~/.codex` | nothing to write | none |
| `~/.agents`, `~/.cursor`, `~/.config/agents`, `~/.config/crush`, `~/.factory` | nothing to write | none; skills bind, roles do not |

## Why the five cannot

- **Antigravity** (`~/.gemini/config`): `agy-tools.md:44` puts the sheet behind
  Antigravity's system-protection boundary and forbids reading or writing it from
  agent tools. Its reader is the disabled plugin hook, and `invoke_subagent`
  accepts only `inherit`, `flash_lite`, `flash` and `pro`, so a Claude alias is
  dropped line by line.
- **OMP**: `omp-tools.md:37` says not to copy Claude aliases into OMP. Binding
  lives in OMP's own `modelRoles` and `task.agentModelOverrides`, which the
  reference says to configure only when the user asks.
- **Codex**: `codex-tools.md:62-65` names the four tiers but no sheet path.
- **The other four**: no `poteto-mode` reference exists for them, so there is no
  path to write.

## OpenCode needs one manual step

`opencode-tools.md:59` requires `~/.config/opencode/pstack-models.md` in the
OpenCode configuration's `instructions` array. Nix does not own that file, so
the sheet is placed but not loaded until that line is added. The sheet carries
tiers and no aliases on purpose: `opencode-tools.md:61` honours a saved choice
only when it names a configured model, so a sheet of Claude aliases would read
as configuration and bind nothing.

## Link farms, not roots

`~/.skillshub` (written by another skill tool), `~/.omp/agent/managed-skills`
and `~/.omp/agent/skills` (two dirs of the one OMP root), and the fourteen
`~/.local/share/skill-packs/*` targets are staging or link farms. None reads a
model sheet.
