# pstack uses transformed Nix derivations across every harness, reuse first

Status: accepted

Upstream `pstack` (`cursor/plugins/pstack`) ships skills, principle leaves, playbooks, and subagents tailored to Cursor that overlap curated catalog skills. To avoid duplicate catalog noise while giving every **Agent harness** consistent skill names, `pstack@cursor-plugins` stays a **Parked plugin** in Claude Code and Nix delivers transformed `pstack` derivations plus playbook extensions across all pickers.

## Considered options

- **Install all upstream pstack leaves verbatim into every harness.** Rejected because adding 24 separate principle leaves and overlapping skills bloats sessions and breaks outside Cursor.
- **Vendor a forked copy of pstack inside this repository.** Rejected because manual forks drift, while Nix build transforms fail fast in tests when upstream anchors move.
- **Keep `pstack@cursor-plugins` active in Claude Code alongside Nix derivations elsewhere.** Rejected because auto-updating Cursor plugin copies conflict with Nix curation, omit local workflow extensions, and diverge from other harnesses.

## Consequences and trade-offs

- Every harness sees one consistent transformed `pstack` subset and collapsed `pstack-principles` skill.
- Playbook extension validation requires `poteto-mode/scripts` copied into the derivation output rather than symlinked outside `$out/playbooks`.
- **Reversal trigger:** If an interactive Claude Code workflow requires uncurated upstream `pstack` plugin commands, re-enable `pstack@cursor-plugins` and switch `pstackDrvs` back to `pickers-outside-claude`.
