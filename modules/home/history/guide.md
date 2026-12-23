## History

- **Folder decisions**: Run `atuin threads list --workspace "$PWD" --exclude-subagents --limit 3` before continuing folder work. Past corrections bind. Read a thread's user prompts with `atuin threads show ID --style ndjson | bjq -r 'select(.role=="user") | .content[]? | .text? // empty'`, because plain `show` prints every message.
- **Past commands**: For exact flags, exit codes or durations, use `ATUIN_SESSION=${ATUIN_SESSION:-$(atuin uuid)} atuin search -c "$PWD" --limit 5 -f '{exit} {duration} {command}' -- 'TERM'`. Add `-e 0` for successes or `--author '$all-user'` for human commands.
- **Tool calls or unknown folder**: Search captured threads with `atuin threads search --limit 5 -- 'TERM'`. Fall back to local session logs on gaps.
- **Evidence**: Redact secrets. Verify against live files and tests before reusing commands.
