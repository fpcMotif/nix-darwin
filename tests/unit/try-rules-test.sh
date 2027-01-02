#!/bin/bash
HOOKS=${1:?claude-hooks bin dir}; SCRIPT=${2:?try-rules.ts}
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
fail=0; n=0
mkdir -p "$TMP/old" "$TMP/new" "$TMP/root/project" "$TMP/long"
for bin in pre-bash repl-guard read-guard; do
  printf '#!%s\ncat >/dev/null\n' "$BASH" >"$TMP/old/$bin"
  cp "$TMP/old/$bin" "$TMP/new/$bin"
done
cat >"$TMP/new/pre-bash" <<EOF
#!$BASH
in=\$(cat)
case "\$in" in
  *danger*) echo '{"hookSpecificOutput":{"permissionDecision":"deny","permissionDecisionReason":"danger denied"}}' ;;
  *swap*) echo '{"hookSpecificOutput":{"updatedInput":{"command":"swapped"}}}' ;;
  *boom*) exit 3 ;;
esac
EOF
chmod +x "$TMP"/old/* "$TMP"/new/*

now=$(date +%s)
call() {
  jq -cn --arg i "$2" --argjson t "$((now - $3))" --arg tool "$4" --argjson input "$5" --argjson err "${6:-false}" \
    '{timestamp:($t|todate),cwd:"/",message:{content:[{type:"tool_use",id:$i,name:$tool,input:$input}]}},
     {timestamp:($t|todate),message:{content:[{type:"tool_result",tool_use_id:$i,is_error:$err}]}}' >>"$1"
}
run() { out=$(bun "$SCRIPT" "$@" 2>&1); rc=$?; }
has() { n=$((n + 1)); case "$out" in *"$1"*) ;; *) fail=$((fail + 1)); printf 'FAIL missing: %s\n%s\n' "$1" "$out" ;; esac; }
lacks() { n=$((n + 1)); case "$out" in *"$1"*) fail=$((fail + 1)); printf 'FAIL unexpected: %s\n%s\n' "$1" "$out" ;; esac; }
exits() { n=$((n + 1)); [ "$rc" -eq "$1" ] || { fail=$((fail + 1)); printf 'FAIL exit want=%s got=%s\n%s\n' "$1" "$rc" "$out"; }; }

log=$TMP/root/project/a.jsonl
call "$log" t1 100 Bash '{"command":"danger one"}'
call "$log" t2 90 Bash '{"command":"danger token=hunter2secret"}' true
call "$log" t3 80 Bash '{"command":"swap me"}'
call "$log" t4 70 Bash '{"command":"ls"}'
call "$log" t5 60 Bash '{"command":"ls"}'
call "$log" t6 900000 Bash '{"command":"danger too old"}'
call "$log" t7 50 Read '{"file_path":"/x"}'
printf '{"tool_use": broken\n' >>"$log"
run "$TMP/old" "$TMP/new" --root "$TMP/root"
exits 0
has "Tried 5 past calls from 1 sessions"
has "NEWLY BLOCKED: 2"
has "1 of these 2 ran without an error"
has "REWRITTEN DIFFERENTLY: 1"
has "new: swapped"
has "token=[hidden]"
lacks hunter2secret
lacks "danger too old"
run "$TMP/new" "$TMP/old" --root "$TMP/root"
has "NO LONGER BLOCKED: 2"
run "$TMP/old" "$TMP/old" --root "$TMP/root"
has "No change"
call "$log" t8 40 Bash '{"command":"boom"}'
run "$TMP/old" "$TMP/new" --root "$TMP/root"
exits 1
has "CRASHED: 1"
run "$TMP/old" "$TMP/missing" --root "$TMP/root"
exits 66
run "$TMP/old"
exits 64

waits=$TMP/long/close.jsonl
for i in 0 1 2 3 4 5 6; do call "$waits" "c$i" "$((400 - i * 25))" Bash '{"command":"sleep 20; date"}'; done
for i in 0 1 2 3 4 5 6; do call "$TMP/long/apart.jsonl" "a$i" "$((9000 - i * 700))" Bash '{"command":"sleep 20; date"}'; done
for i in 0 1 2 3 4 5 6; do call "$TMP/long/script.jsonl" "repl_$i" "$((400 - i * 25))" Bash '{"command":"sleep 20; date"}'; done
run "$TMP/old" "$HOOKS" --root "$TMP/long"
exits 0
has "Tried 21 past calls from 3 sessions"
has "NEWLY BLOCKED: 1"
has "Short waits over"

printf '%s checks, %s failed\n' "$n" "$fail"
[ "$fail" -eq 0 ]
