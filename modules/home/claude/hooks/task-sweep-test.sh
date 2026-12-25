#!/bin/bash
HOOK=${1:-$(dirname "$0")/../../../../result/bin/task-sweep}
unset TASK_SWEEP_OFF
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fail=0; n=0
ok() {
  n=$((n + 1))
  if ! eval "$2"; then fail=$((fail + 1)); printf 'FAIL %s\n' "$1"; fi
}
task() { jq -nc --arg id "$1" --arg c "$2" --arg t "${3:-shell}" --arg s "${4:-running}" '{id:$id,type:$t,status:$s,description:"d",command:$c}'; }
stop() {
  session=$1; shift
  printf '%s\n' "$@" | jq -sc --arg t "$work/$session.jsonl" \
    '{hook_event_name:"Stop",stop_hook_active:false,transcript_path:$t,background_tasks:.}'
}
reason() { printf '%s' "$out" | jq -r .reason; }

server=$(task b1 "bun server.ts")
out=$(stop s1 "$server" | "$HOOK")
ok "running shell task blocks the stop" '[ "$(printf "%s" "$out" | jq -r .decision)" = block ]'
ok "reason names the task" 'reason | grep -qF "b1: bun server.ts"'
out=$(stop s1 "$server" | "$HOOK"); ok "a task is asked about once" '[ -z "$out" ]'
out=$(stop s1 "$server" "$(task b2 "tail -f x")" | "$HOOK")
ok "only the new task is listed" 'reason | grep -qF "b2: tail -f x" && ! reason | grep -qF "b1:"'
out=$(stop s2 "$server" | "$HOOK"); ok "sessions are separate" '[ -n "$out" ]'
printf 'b1 %s\n' "$(($(date +%s) - 1801))" > "$work/s2/task-sweep"
out=$(stop s2 "$server" | "$HOOK"); ok "asked again after 30 minutes" '[ -n "$out" ]'
out=$(stop s2 "$server" | "$HOOK"); ok "then quiet again" '[ -z "$out" ]'

out=$(stop s3 "$(task a1 "" subagent)" "$(task b3 "ls" shell completed)" | "$HOOK"); ok "agents and finished tasks pass" '[ -z "$out" ]'
out=$(stop s3 | "$HOOK"); ok "no tasks pass" '[ -z "$out" ]'
long=$(for _ in $(seq 1 300); do printf '好'; done)
out=$(stop s4 "$(task b4 "$long")" | "$HOOK")
ok "long command is cut on a character" '[ "$(reason | grep -o "好" | wc -l)" -eq 160 ]'
out=$(stop s5 "$server" | TASK_SWEEP_OFF=1 "$HOOK"); ok "off switch" '[ -z "$out" ]'
out=$(stop s5 "$server" | jq -c '.hook_event_name="SubagentStop"' | "$HOOK"); ok "other events pass" '[ -z "$out" ]'
: > "$work/blocked"
out=$(stop s5 "$server" | jq -c --arg t "$work/blocked/s.jsonl" '.transcript_path=$t' | "$HOOK"); ok "failed save never blocks" '[ -z "$out" ]'
out=$(printf 'not json' | "$HOOK"); rc=$?; ok "bad input passes" '[ -z "$out" ] && [ "$rc" -eq 0 ]'

printf '%s/%s rows passed\n' "$((n - fail))" "$n"
[ "$fail" -eq 0 ]
