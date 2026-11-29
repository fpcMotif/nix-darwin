#!/bin/bash
[ -n "${VESALIUS_LANGUAGE_GUARD_OFF:-}" ] && exit 0
command -v jq >/dev/null 2>&1 || exit 0
INPUT=$(cat 2>/dev/null) || exit 0
TARGET=$(printf '%s' "$INPUT" | jq -r '[.tool_input.target?, .tool_input.focus?, .tool_input.path?] | map(select(type == "string")) | .[0] // empty' 2>/dev/null) || exit 0
REPO=$(printf '%s' "$INPUT" | jq -r '.cwd // "."' 2>/dev/null) || REPO=.
FILE=${TARGET%%[#:]*}
if printf '%s\n' "$FILE" | grep -Eqi '\.(zig|rs|go|c|h|cc|cpp|py)$'; then
  printf '%s\n' "vesalius-language-guard: vesalius resolves only TypeScript and Swift, so $FILE returns \"no declarations\". Outline it with 'codedb $REPO outline $FILE'. For a symbol use mcp__codedb__codedb_explain, for callers codedb_callpath, with project=$REPO." >&2
  exit 2
fi
exit 0
