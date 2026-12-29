# Codex setup ownership

Nix manages machine defaults in `/etc/codex/config.toml` (`modules/home/agent-instructions/codex/config.toml`, LSP from `modules/shared/codex-lsp.nix`); Codex owns writable user overrides in `~/.codex/config.toml` (model, reasoning, project trust, plugins, UI state).

## Layered rules and profiles

- `~/.codex/AGENTS.md` supplies policy; `~/.codex/guidance/` holds personal conventions; skills supply procedures; MCP tools execute actions.
- Set the model and its reasoning effort in `~/.codex/config.toml`. Nix writes no per-job routing and no `<name>.config.toml` profiles.
- Check a profile you add yourself with `codex -p <name> mcp list` (checks config syntax, not server readiness).

## Skill ownership

- Check resolved symlink paths before editing a skill (Nix store targets are immutable; plugin caches update through their plugin).
- For ordinary UI work, select `better-*`; explicit requests for another design skill take precedence without repeating equivalent audits.

## MCP failure boundary

Executable presence, config loading, tool discovery, and live tool calls establish different facts; verify and report them separately when diagnosing a missing MCP tool.
