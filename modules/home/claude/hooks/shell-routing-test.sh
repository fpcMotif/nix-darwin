#!/bin/bash
HOOK=${1:-$(dirname "$0")/../../../../result/bin/shell-routing}
ADAPTER=${2:-$(dirname "$0")/../adapter.md}
fail=0
expect() { if [ "$2" != "$3" ]; then fail=$((fail + 1)); printf 'FAIL %s\n  got:  %s\n  want: %s\n' "$1" "$2" "$3"; fi; }

out=$(printf '{}' | "$HOOK")
expect "event name" "$(printf '%s' "$out" | jq -r .hookSpecificOutput.hookEventName)" "SessionStart"
expect "context carries surviving routes" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("Edit/Write") and contains("uv run") and contains("bun for JS scripts") and contains("jj/jj pr") and contains("PIPESTATUS")')" true
expect "context names the command rewrites" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("sed -n->bat") and contains("curl->ax") and contains("du -sh->bdu -sh")')" true
expect "context names the search, find, list, copy, and cd tools to type, not their rewrites" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("bgrep -n PAT DIR") and contains("bfd -g GLOB DIR") and contains("blsd -la DIR") and contains("fcp SRC DST") and contains("z DIR") and (contains("grep -r->bgrep") or contains("cp->fcp") or contains("cd->z") | not)')" true
expect "context says Bash starts in the session directory" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("Bash starts in the session directory: write each command bare")')" true
expect "context drops retired rewrites" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("tsc --noEmit")')" false
expect "context names the denied and nudged commands and their replacements" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("denies sed -i (use Edit). For other du forms (use bdu -d 1 DIR)") and contains("type that one next time") and (contains("dust") | not)')" true
expect "context says quoted git init is denied" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("plain git init and git worktree add (quoted paths or extra flags are denied")')" true
resumed=$(printf '{"source":"resume"}' | "$HOOK")
expect "resume skips duplicate injection" "$resumed" ""
sub=$(printf '{"hook_event_name":"SubagentStart","agent_id":"a1","agent_type":"general-purpose"}' | "$HOOK")
expect "subagent event name" "$(printf '%s' "$sub" | jq -r .hookSpecificOutput.hookEventName)" "SubagentStart"
expect "subagent context carries the routes and the write denials" \
  "$(printf '%s' "$sub" | jq -r '.hookSpecificOutput.additionalContext | contains("Type these directly") and contains("heredoc") and contains("create with Write") and contains("sleep-poll")')" true
expect "session context omits the subagent clause" \
  "$(printf '%s' "$out" | jq -r '.hookSpecificOutput.additionalContext | contains("sleep-poll")')" false
expect "web-fetch subagent has no shell, so no routes" \
  "$(printf '{"hook_event_name":"SubagentStart","agent_type":"web-fetch"}' | "$HOOK")" ""
expect "the adapter does not repeat the routes" "$(grep -c -F -- '**Shell guard**' "$ADAPTER")" 0
codex_out=$(printf '{}' | "$HOOK" --codex)
expect "codex session context uses apply_patch and bat -pp" \
  "$(printf '%s' "$codex_out" | jq -r '.hookSpecificOutput.additionalContext | contains("apply_patch") and contains("bat -pp") and contains("bdu -d 1 DIR") and (contains("dust") | not) and (contains("Edit/Write") | not)')" true
expect "codex session context names the sed -i denial" \
  "$(printf '%s' "$codex_out" | jq -r '.hookSpecificOutput.additionalContext | contains("denies sed -i (use apply_patch)")')" true
codex_sub=$(printf '{"hook_event_name":"SubagentStart","agent_id":"a1","agent_type":"default"}' | "$HOOK" --codex)
expect "codex subagent context uses apply_patch and bat -pp" \
  "$(printf '%s' "$codex_sub" | jq -r '.hookSpecificOutput.additionalContext | contains("apply_patch") and contains("bat -pp") and (contains("read with Read") | not)')" true

cm_out=$(CLAUDE_CODE_EXPERIMENTAL_CODE_MODE=1 "$HOOK" <<< '{}')
expect "code mode session context carries REPL, fff, codedb, and vesalius routes"   "$(printf '%s' "$cm_out" | jq -r '.hookSpecificOutput.additionalContext | contains("a command string runs with $(CMD)") and contains("run in another directory with tool flags") and contains("(z ${DIR} && CMD)") and contains("never .cwd()") and contains("file(PATH).slice(A, N)") and contains("edit(PATH, [[old, next]])") and contains("write(PATH, text)") and contains("vesalius outline FILE --repo REPO") and contains("codedb REPO outline FILE") and contains("tools.mcp__fff__grep({query, path, definitions_only})") and contains("tools.mcp__fff__multi_grep({patterns, constraints})") and contains("tools.mcp__fff__find_files({query, path})") and contains("fff takes no repo argument") and (contains("{repo") | not)')" true
cm_codex=$(CLAUDE_CODE_EXPERIMENTAL_CODE_MODE=1 "$HOOK" --codex <<< '{}')
expect "codex ignores claude code mode flag"   "$(printf '%s' "$cm_codex" | jq -r '.hookSpecificOutput.additionalContext | contains("file(PATH).slice(A, N)")')" false

[ "$fail" -eq 0 ] || exit 1
echo "shell-routing: all checks passed"
