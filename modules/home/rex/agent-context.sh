#!/bin/sh
[ "${CLAUDE_CODE_ENTRYPOINT-}" = claude-desktop ] && exit 0
rex --timeout 5s __internal session-start --agent claude 2>/dev/null || true
