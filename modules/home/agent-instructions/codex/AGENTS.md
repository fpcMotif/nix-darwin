# AGENTS.md (Codex adapter)

## Codex

- **Configure**: Before changing Codex instructions, skills, profiles, MCP, or settings, read `~/.codex/guidance/setup.md`.
- **Edit**: Use `apply_patch` for file changes. Track a plan when dependencies or uncertainty require it.
- **Tools**: Use tools exposed in the current session. Translate examples to their available equivalents.
- **Skills**: Use the user's named skill. Otherwise load the narrowest skill whose workflow helps the requested outcome.
- **Proof**: Tool configuration, discovery, and a successful harmless call establish separate facts.

## Search

Search with FFF and CodeDB first: one call returns a ranked, bounded answer.

- **Known path**: Read the needed span directly.
- **File name**: FFF `find_files` with one or two terms.
- **Identifier**: FFF `grep`; batch spellings in one `multi_grep`.
- **Symbol**: CodeDB `codedb_explain` with `name` and `project=<repo>`.
- **Call chain**: CodeDB `codedb_callpath`.
- **Task**: CodeDB `codedb_context` with `semantic=local` and `project=<repo>`.
- **Folder**: CodeDB `codedb_list_dir` or `blsd --tree --depth 2 --gitignore DIR`.
- **Other repo**: Run `codedb DIR outline FILE` or `codedb DIR search TEXT` first. The CLI indexes DIR, and then CodeDB calls with `project=DIR` work. Confirm the checkout before editing.
- **Fallback**: After an MCP call fails, use the `codedb` CLI (`codedb <repo> explain SYM`), then scoped `bgrep`, `bfd`, or direct reads, and name the failure.
