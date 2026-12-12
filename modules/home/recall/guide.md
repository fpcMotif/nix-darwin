## History

- **Folder decisions**: Run `recall brief` before continuing folder work. Past corrections bind. Find exact wording with `recall grep REGEX` or `recall show N`.
- **Past commands**: For exact flags, exit codes or durations, use `ATUIN_SESSION=${ATUIN_SESSION:-$(atuin uuid)} atuin search -c "$PWD" --limit 5 -f '{exit} {duration} {command}' -- 'TERM'`. Add `-e 0` for successes or `--author '$all-user'` for human commands.
- **Tool calls or unknown folder**: Search captured threads with `atuin threads search --limit 5 -- 'TERM'`. Fall back to local session logs on gaps.
- **Evidence**: Redact secrets. Verify against live files and tests before reusing commands.
