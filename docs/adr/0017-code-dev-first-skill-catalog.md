# Skill catalog is code-dev-first with Nix-curated global skills and domain packs

Status: accepted

Every skill enabled globally adds frontmatter tokens to every session in every repository. To balance token budget, cross-repo convenience, and one canonical owner per workflow stage:
1. Nix owns Claude Code and non-Claude **Skill bundle** delivery uniformly (`includeClaude = true`), while `mattpocock-skills@mattpocock` and `pstack@cursor-plugins` stay **Parked plugins**.
2. The global bundle curates `19` `mattpocock-skills` entries (`implement`, `implement-spec`, and `handoff` stay retired in favor of `poteto-mode` playbooks), `16` transformed `pstack` derivations, `4` Addy `agent-skills` Tier-1 core skills (`security-and-hardening`, `observability-and-instrumentation`, `deprecation-and-migration`, trimmed `constraint-driven-development`), and core local skills (`ubiquitous-language`, `design-an-interface`, and `claude-handoff` retired).
3. Domain-specific skills live in optional **Skill packs** (`pack-design`, `pack-motion`, `pack-mobile`, `pack-convex`, and `pack-web` from Addy `agent-skills`) for on-demand loading through `skill-router`.

## Considered options

- **Keep auto-updating `mattpocock-skills` and `pstack` plugins active in Claude Code.** Rejected because plugin auto-updates bypass Nix hygiene checks, load uncurated skills, and cause Claude vs picker drift.
- **Install all upstream Addy `agent-skills` entries into the global bundle.** Rejected because most overlap curated `mattpocock-skills` or `pstack` owners (`tdd`, `code-review`, `diagnosing-bugs`, `simplify`, `grilling`), bloating frontmatter context.
- **Move all authoring and project-management skills into per-repo `.agents/skills/` folders.** Rejected because spec, issue, and skill authoring occur across repositories where zero-setup global availability pays for its small token cost.

## Consequences and trade-offs

- All global **Skill bundle** changes flow through flake locks (`flake.lock`) and Nix checks (`unit-skill-hygiene`, `unit-pstack-hygiene`, `unit-pstack-commands`, `unit-pstack-playbooks`).
- Web-specific Addy skills (`api-and-interface-design`, `accessibility-engineering`, `performance-optimization`, `shipping-and-launch`, `ci-cd-and-automation`) require `skill-router pack add web` in repos that need them.
- Vendored skills under `modules/home/skills/` and cloud-injected `anthropic-skills:*` runtime skills remain outside flake input bumps.
- **Reversal trigger:** If a curated upstream skill becomes unusable without a feature shipped between flake updates, move that subset back into an active Claude plugin or local override.
