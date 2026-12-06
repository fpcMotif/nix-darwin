# Skill catalog is code-dev-first with Nix-curated global skills and domain packs

Status: accepted

Every skill enabled globally adds frontmatter tokens to every session. To balance token budget and canonical workflow ownership, Nix owns the curated global **Skill bundle** across harnesses (keeping `mattpocock-skills` and `pstack` as **Parked plugins**), while domain-specific skills stay in optional **Skill packs** loaded per repo.

## Considered options

- **Keep auto-updating plugins active in Claude Code.** Rejected because plugin auto-updates bypass Nix hygiene checks and cause Claude vs picker drift.
- **Install all upstream Addy `agent-skills` entries globally.** Rejected because domain skills overlap curated global owners and bloat frontmatter context.
- **Move all authoring skills into per-repo `.agents/skills/` folders.** Rejected because spec and skill authoring span all repositories.

## Consequences and trade-offs

- Global **Skill bundle** changes flow through flake locks and Nix skill hygiene checks.
- Web-specific Addy skills stay in `pack-web` and require per-repo opt-in via `skill-router`.
- **Reversal trigger:** If a curated upstream skill requires updates between flake locks, move that subset back to a local override or active plugin.
