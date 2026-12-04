# pstack uses transformed Nix derivations across every harness, reuse first

Status: accepted

Upstream `pstack` (`cursor/plugins/pstack`) ships 44 skills, 24 principle leaves, playbooks, and subagents tailored to Cursor. Several skills duplicate curated catalog skills (`tdd`, `teach`, `prototype`, `wait-what`, `writing-for-agents`, `diagnosing-bugs`, `simplify`, `code-review`). To avoid duplicate catalog noise while giving every agent harness consistent skill names:
1. Claude Code parks `pstack@cursor-plugins` in `disabledClaudePlugins` and reads the transformed Nix derivations (`15` selected skills including `blast-radius`, `correct`, and `reflect`, plus collapsed `pstack-principles`), `~/.claude/agents/poteto-agent.md`, and `~/.claude/pstack-models.md`.
2. Non-Claude **Agent harnesses** receive the same Nix-transformed `pstack` skills (`16` derivations total) through shared picker directories.
3. Nix installs playbook extensions (`feature-ext.md`, `bug-fix-ext.md`, `opening-a-pr-ext.md`, `autonomous-ext.md`) into `~/.agents/playbooks/` and validates every `extends:` anchor against `poteto-mode` bundled playbooks during Nix checks.

## Considered options

- **Install all upstream pstack leaves verbatim into every harness.** Rejected because adding 24 separate principle leaves and overlapping skills bloats sessions and leaves Cursor-specific references broken outside Cursor.
- **Vendor a forked copy of pstack inside this repository.** Rejected because manual forks drift, while Nix build transforms over the pinned input fail fast in `unit-pstack-hygiene` if an upstream anchor changes.
- **Keep `pstack@cursor-plugins` active in Claude Code alongside Nix derivations elsewhere.** Rejected because auto-updating Cursor plugin copies conflict with Nix curation, omit local workflow extensions (`tdd`, `code-review`, `jj`), and diverge from other harnesses.

## Consequences and trade-offs

- Every harness sees one consistent `16`-derivation `pstack` subset and `pstack-principles` index instead of split Claude vs picker versions.
- `pstack@cursor-plugins` remains parked in `disabledClaudePlugins` so existing plugin caches stay harmless without registering duplicate skills.
- Playbook extension validation (`unit-pstack-playbooks`) requires `poteto-mode/scripts` to copy into the derivation output rather than symlinking outside `$out/playbooks`.
- **Reversal trigger:** If an interactive Claude Code workflow requires uncurated upstream `pstack` plugin commands that cannot be transformed in Nix, re-enable `pstack@cursor-plugins` and switch `pstackDrvs` back to `pickers-outside-claude`.
