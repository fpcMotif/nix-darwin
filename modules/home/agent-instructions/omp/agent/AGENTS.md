# AGENTS.md (OMP adapter)

## OMP

- **Delegate**: Use `scout` for lookup, `sonic` for quick fixes, and `task` for general implementation.
- **Integrate**: The main agent reviews worker results and verifies combined behavior.
- **Review**: Use `reviewer` for substantive changes and `security-reviewer` for security work.
- **Design**: Use `designer` for difficult visual decisions and the vision role for routine image work.
- **Diagnose**: Use `oracle` for ambiguous architecture, uncertain diagnosis, or two failed fixes.
- **Escalate**: Move a task to a stronger configured role when its current model cannot complete it.
- **Eval**: Use native `read`, `edit`, `grep`, `glob`, `lsp`, or `bash` for a single lookup. Batch >=2 independent lookups, Python/JS analysis (instead of `bash` `python3` heredocs), output filtering, or MCP search into one `eval` cell.
- **Complete**: For bulk work or blocking advisor notes, load `~/.omp/agent/managed-skills/omp-completion-and-advisor/SKILL.md`.

## Search

In `eval`, call the mounted MCP globals `fff` (`help://eval/fff`), `codedb` (`help://eval/codedb`), and `vesalius` (`help://eval/vesalius`) in parallel (`Promise.allSettled`) and return only the filtered answer.

- **Known path**: Read the needed span directly; for files >300 lines, outline first (`vesalius.outline` for TS/Swift or `codedb` CLI outline).
- **File names & identifiers**: Call `fff.find_files`, `fff.grep` (`definitions_only` for declarations), and `fff.multi_grep` with `repo` set to the checkout root; use native `grep` for a single quick check.
- **Symbols, call chains & task context**: Call `codedb.codedb_explain`, `codedb.codedb_callpath`, and `codedb.codedb_context` (`semantic: "local"`) with `project` set to the checkout root; use `vesalius.usages` / `vesalius.feature_map` or native `lsp` for TS/Swift.
- **Folder**: `codedb.codedb_list_dir` or `blsd --tree --depth 2 --gitignore DIR`.
- **Fallback**: After an MCP call fails, use scoped `bgrep`, `bfd`, `glob`, or direct reads, and name the failure.
