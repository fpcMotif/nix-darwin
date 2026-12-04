#!/bin/bash
# Antigravity fails closed on a non-zero exit, so every path prints a decision and exits 0.
allow() { printf '{"decision":"allow"}\n'; exit 0; }
command -v jq >/dev/null 2>&1 || allow
INPUT=$(cat 2>/dev/null) || allow
EVENT=$(printf '%s' "$INPUT" | jq -r '.hookEventName // "PreToolUse"' 2>/dev/null)
CWD=$(printf '%s' "$INPUT" | jq -r '.cwd // .toolCall.args.Cwd // .workspacePaths[0] // empty' 2>/dev/null)
if [ "$EVENT" = SessionStart ]; then
  if [ -n "$CWD" ] && { [ -e "$CWD/.git" ] || [ -e "$CWD/.jj" ]; } && command -v codedb >/dev/null 2>&1; then
    if codedb "$CWD" status 2>/dev/null | grep -q 'not indexed'; then
      nohup codedb "$CWD" reindex >/dev/null 2>&1 &
    fi
  fi
  printf '{}\n'
  exit 0
fi
TOOL=$(printf '%s' "$INPUT" | jq -r '.toolCall.name // empty' 2>/dev/null)
if [ "$TOOL" = read_file ]; then
  [ -n "${SEARCH_GUARD_OFF:-}" ] && allow
  START=$(printf '%s' "$INPUT" | jq -r '.toolCall.args.StartLine // empty' 2>/dev/null)
  END=$(printf '%s' "$INPUT" | jq -r '.toolCall.args.EndLine // empty' 2>/dev/null)
  OFFSET=$(printf '%s' "$INPUT" | jq -r '.toolCall.args.ByteOffset // empty' 2>/dev/null)
  { [ -n "$START" ] || [ -n "$END" ] || [ -n "$OFFSET" ]; } && allow
  TARGET=$(printf '%s' "$INPUT" | jq -r '.toolCall.args.Path // empty' 2>/dev/null)
  [ -z "$TARGET" ] && allow
  case "$TARGET" in
    *.zig|*.rs|*.go|*.ts|*.tsx|*.js|*.jsx|*.mjs|*.cjs|*.py|*.swift|*.c|*.h|*.cc|*.cpp|*.hpp|*.java|*.kt|*.sh) ;;
    *) allow ;;
  esac
  [ -f "$TARGET" ] || allow
  LINES=$(wc -l < "$TARGET" 2>/dev/null | tr -d " " || echo 0)
  if [ "$LINES" -gt "${READ_GUARD_MAX_LINES:-300}" ]; then
    REPO=${CWD:-$(dirname "$TARGET")}
    jq -cn --arg f "$TARGET" --arg l "$LINES" --arg r "$REPO" \
      '{decision:"deny",reason:("search-guard: " + $f + " has " + $l + " lines. Inspect its symbols first with '\''codedb " + $r + " outline " + $f + "'\'' or '\''vesalius outline " + $f + "'\'', then call read_file with StartLine and EndLine.")}'
    exit 0
  fi
  allow
fi
[ "$TOOL" = run_command ] || allow
CMD=$(printf '%s' "$INPUT" | jq -r '.toolCall.args.CommandLine // empty' 2>/dev/null)
[ -z "$CMD" ] && allow
# Antigravity's terminal has no one to press q, so a full-screen program never exits.
if printf '%s' "$CMD" | grep -Eq '(^|[;&|(]|&&|\|\|)[[:space:]]*(btm|top|htop|less|more|watch|vi|vim|nvim)([[:space:]]|$)'; then
  jq -cn '{decision:"deny",reason:"Full-screen programs wait for a key that never comes here. Use a one-shot command instead: procs --sortd cpu | head -n 20 for processes, bat -pp -r A:B FILE to read a file."}'
  exit 0
fi
CLAUDE_PAYLOAD=$(jq -cn --arg c "$CMD" --arg d "$CWD" '{tool_name:"Bash",tool_input:{command:$c},cwd:$d}')

for guard in "$@"; do
  [ -f "$guard" ] || continue
  reason=$(printf '%s' "$CLAUDE_PAYLOAD" | bash "$guard" 2>&1 >/dev/null)
  if [ "$?" -eq 2 ]; then
    jq -cn --arg r "$reason" '{decision:"deny",reason:($r
      | gsub("the Edit tool"; "edit_file") | gsub("the Write tool"; "write_file")
      | gsub("Edit tool"; "edit_file") | gsub("Write tool"; "write_file"))}'
    exit 0
  fi
done
allow
