#!/bin/bash
HOOK=${1:-$(dirname "$0")/../../../../result/bin/shell-routing}
ADAPTER=${2:-$(dirname "$0")/../claude-adapter.md}
fail=0
expect() { if [ "$2" != "$3" ]; then fail=$((fail + 1)); printf 'FAIL %s\n  got:  %s\n  want: %s\n' "$1" "$2" "$3"; fi; }

out=$(printf '{}' | "$HOOK")
expect "event name" "$(printf '%s' "$out" | jq -r .hookSpecificOutput.hookEventName)" "SessionStart"
expect "context carries surviving routes" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("Edit/Write") and contains("uv run") and contains("jj/jj pr") and contains("PIPESTATUS")')" true
expect "context drops retired rewrites" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("z DIR") or contains("fcp SRC DST") or contains("tsc --noEmit")')" false
resumed=$(printf '{"source":"resume"}' | "$HOOK")
expect "resume skips duplicate injection" "$resumed" ""
expect "the adapter does not repeat the routes" "$(grep -c -F -- '**Shell guard**' "$ADAPTER")" 0

[ "$fail" -eq 0 ] || exit 1
echo "shell-routing: all checks passed"
