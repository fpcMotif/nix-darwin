# Per-project Effect-TS skill (devShell-scoped)

`effect-ts` stays out of the global bundle (`modules/home/skill-bundle.nix` keeps `enableAll = [ ]`) so unrelated repos pay zero frontmatter tokens and Effect repos match their local version.

## Use it in an Effect repo

1. Copy `devshell.flake.nix` into the project as `flake.nix` (or merge `inputs`/`devShells`).
2. Add `use flake` to `.envrc` and run `direnv allow` (or `nix develop`).
3. On shell entry, the skill copies into `.claude/skills/effect-ts` and `.agents/skills/effect-ts` (`repo > workspace > user` precedence).

## Notes

- Non-store directories are never overwritten unless `AGENT_SKILLS_FORCE=1`.
- Add `/.claude/skills/effect-ts` and `/.agents/skills/effect-ts` to `.gitignore`.
- Re-enable globally by adding `"effect-ts"` in `modules/home/skill-bundle.nix`.
