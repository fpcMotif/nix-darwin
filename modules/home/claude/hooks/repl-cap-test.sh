#!/bin/bash
HOOK=${1:-$(dirname "$0")/../../../../result/bin/repl-cap}
unset REPL_CAP_OFF REPL_MAX_CHARS
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fail=0; n=0
ok() {
  n=$((n + 1))
  if ! eval "$2"; then fail=$((fail + 1)); printf 'FAIL %s\n' "$1"; fi
}
payload() {
  jq -nc --arg r "$1" --arg o "$2" --arg e "$3" --arg t "$work/s1.jsonl" --arg tool "${4:-REPL}" --arg id "${5:-toolu_1}" \
    '{hook_event_name:"PostToolUse",tool_name:$tool,tool_use_id:$id,transcript_path:$t,tool_response:{code:"x",result:$r,stdout:$o,stderr:$e,images:[{id:7}]}}'
}
field() { printf '%s' "$out" | jq -r ".hookSpecificOutput.updatedToolOutput.$1"; }
size() { printf '%s' "$out" | jq "[.hookSpecificOutput.updatedToolOutput | $1 | length] | add"; }
rep() { head -c "$2" /dev/zero | tr '\0' "$1"; }
saved="$work/s1/tool-results/repl-toolu_1.txt"

out=$(payload "$(rep a 12000)" "$(rep b 8000)" "" | "$HOOK")
ok "exactly 20000 characters pass untouched" '[ -z "$out" ] && [ ! -e "$saved" ]'

out=$(payload "START$(rep a 30000)END" "short log" "" | "$HOOK")
ok "event name" '[ "$(printf "%s" "$out" | jq -r .hookSpecificOutput.hookEventName)" = PostToolUse ]'
ok "long result is capped" '[ "$(size .result)" -lt 20500 ] && [ "$(size .result)" -gt 19000 ]'
ok "head and tail survive" '[[ "$(field result)" == START*END ]]'
ok "marker names the saved file" 'field result | grep -qF "$saved"'
ok "short field is untouched" '[ "$(field stdout)" = "short log" ]'
ok "other fields are untouched" '[ "$(field "images[0].id")" = 7 ] && [ "$(field code)" = x ]'
ok "saved file holds the whole result" 'grep -qF "START$(rep a 30000)END" "$saved"'
ok "saved file is private" '[ -n "$(find "$saved" -perm 600)" ]'

out=$(payload "$(rep a 15000)" "$(rep b 15000)" "$(rep c 15000)" | "$HOOK")
ok "combined fields are capped" '[ "$(size ".result, .stdout, .stderr")" -lt 21500 ]'

wide=$(for _ in $(seq 1 300); do printf '好'; done)
out=$(payload "$wide" "" "" | REPL_MAX_CHARS=300 "$HOOK")
ok "characters are counted, not bytes" '[ -z "$out" ]'
out=$(payload "$wide" "" "" | REPL_MAX_CHARS=100 "$HOOK")
ok "cut falls on a character boundary" '[ "$(printf "%s" "$out" | jq "[.hookSpecificOutput.updatedToolOutput.result | match(\"好\"; \"g\")] | length")" = 100 ] && ! field result | grep -qF "�"'

big=$(rep a 30000)
out=$(payload "$big" "" "" Poll | "$HOOK"); ok "other tools pass" '[ -z "$out" ]'
out=$(payload "$big" "" "" REPL ../../evil | "$HOOK"); ok "unsafe id leaves output whole" '[ -z "$out" ]'
out=$(payload "$big" "" "" | REPL_CAP_OFF=1 "$HOOK"); ok "off switch" '[ -z "$out" ]'
out=$(payload "$big" "" "" | REPL_MAX_CHARS=junk "$HOOK"); ok "bad limit falls back to 20000" '[ -n "$out" ]'
: > "$work/blocked"
out=$(payload "$big" "" "" | jq -c --arg t "$work/blocked/s.jsonl" '.transcript_path=$t' | "$HOOK"); ok "failed save leaves output whole" '[ -z "$out" ]'
out=$(printf 'not json' | "$HOOK"); rc=$?; ok "bad input passes" '[ -z "$out" ] && [ "$rc" -eq 0 ]'

printf '%s/%s rows passed\n' "$((n - fail))" "$n"
[ "$fail" -eq 0 ]
