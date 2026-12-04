# Skill visibility owns each harness's off list

Status: accepted

Claude Code and Codex previously kept separate hand-written "off" lists that did not consult `modules/home/skill-placement.nix`. Those lists accumulated dead entries (`migrate-to-shoehorn`) and partial hides (`qa` disabled in `~/.agents/skills` while still active in `~/.codex/skills`). We extended `skill-placement.nix` to compute **Skill visibility** (`skillPlacement.visibility.<harness>.<id>` = `on | off | absent`) from `harnessReads`, placed skills, `bundleSkills`, `foreignSkills`, and `skillsOff`. Claude's `skillOverrides: "off"` and Codex's `/etc/codex/config.toml` `[[skills.config]]` off entries generate directly from that output. With `mattpocock-skills@mattpocock` and `pstack@cursor-plugins` parked in `disabledClaudePlugins`, `skillPlacement` also owns Claude Code links for the shared **Skill bundle** (`includeClaude = true`) and `pstack` skills (`pickers`).

## Considered options

- **Create a separate visibility module that imports `skill-placement.nix`.** Rejected because it needed the exact same host and harness tables, showing placement and visibility belong in one module.
- **Keep hand-maintained off lists inside `claude.nix` and `codex.nix`.** Rejected because hand-maintained lists allowed dead skill IDs and unhidden mirror paths to drift silently.
- **Change the `Skill audience` of `qa` and `request-refactor-plan` instead of turning them off in Codex.** Rejected because Codex shares `~/.agents/skills` with Droid, Pi, and Antigravity, so dropping them from `~/.agents/skills` strips them from those harnesses too.
- **Compute visibility inside `skill-placement.nix` and enforce guide pointer resolution in `integration-configurations-eval` (chosen).** This fails the build if an `off` skill is absent from the harness directories or if a guide references an `off` or `absent` skill.

## Consequences and trade-offs

- Adding a new **Skill host** directory or **Agent harness** requires updating `harnessReads` in `modules/home/skill-placement.nix` so visibility checks stay accurate.
- Built-in runtime skills (`notebooklm`), **Parked skills**, hand-installed Claude plugins (`eli5`), and external plugin caches in Antigravity (`~/.gemini/config/plugins`) or Codex (`~/.codex/plugins`) stay outside `skillPlacement.visibility`.
- **Reversal trigger:** If every harness reads only its own dedicated skill directory instead of sharing `~/.agents/skills`, replace `skillsOff` with `Skill audience` lists.
