# Skill visibility owns each harness's off list

Status: accepted

Claude Code and Codex previously kept separate hand-written "off" lists that drifted from `modules/home/skill-placement.nix`. `skill-placement.nix` now computes **Skill visibility** (`on | off | absent`), generating Claude `skillOverrides` and Codex `[[skills.config]]` off entries from one source.

## Considered options

- **Create a separate visibility module that imports `skill-placement.nix`.** Rejected because it needed the exact same host and harness tables.
- **Keep hand-maintained off lists inside `claude.nix` and `codex.nix`.** Rejected because hand-maintained lists allowed dead IDs and unhidden mirror paths to drift silently.
- **Change the `Skill audience` of `qa` and `request-refactor-plan` instead of turning them off in Codex.** Rejected because Codex shares `~/.agents/skills` with Droid, Pi, and Antigravity, so dropping them from `~/.agents/skills` strips them from those harnesses too.

## Consequences and trade-offs

- Adding a new **Skill host** or **Agent harness** requires updating `harnessReads` in `modules/home/skill-placement.nix`.
- Built-in runtime skills (`notebooklm`), **Parked skills**, hand-installed plugins (`eli5`), and external plugin caches stay outside `skillPlacement.visibility`.
- **Reversal trigger:** If every harness reads only its own dedicated skill directory instead of sharing `~/.agents/skills`, replace `skillsOff` with `Skill audience` lists.
