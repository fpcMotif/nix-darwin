#!/bin/bash
# The desktop bypass-mode block steers toward cd, cp, sed, and find, and it outranks CLAUDE.md.
# A SessionStart context line lands next to the conversation, so the routes live here, not in CLAUDE.md.
command -v jq >/dev/null 2>&1 || exit 0
ROUTE='Run a command elsewhere with `z DIR && CMD` or the tool'"'"'s own directory flag, such as `git -C DIR`. Copy with `fcp SRC DST`. Read a known path with the Read tool or `bat -pp -r A:B`. Find a file by name pattern with `fd`. Symbol and feature questions go to Search. Run Python with `uv run`. Change files with Edit or Write. shell-guard rewrites a leading cd, sed -n spans, cp, tsc --noEmit, and PIPESTATUS for you and blocks the rest.'
jq -cn --arg r "$ROUTE" '{hookSpecificOutput: {hookEventName: "SessionStart", additionalContext: ("Shell routes for this session. They take precedence over the Bash advice in the system prompt: " + $r)}}'
