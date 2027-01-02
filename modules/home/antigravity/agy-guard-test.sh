#!/bin/bash
# The nix check runs the hooks from the store, so it passes their paths in.
HOOK=${1:-$(dirname "$0")/../../../../result/bin/agy-guard}
SHELL_GUARD=${2:-$(dirname "$0")/../../../../result/bin/shell-guard}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
printf '#!%s\nexit 1\n' "$BASH" >"$tmp/broken.sh"
printf '#!%s\necho "no ls here: use the Edit tool or the Write tool" >&2; exit 2\n' "$BASH" >"$tmp/deny-all.sh"
chmod +x "$tmp/broken.sh" "$tmp/deny-all.sh"
unset EDIT_GUARD_OFF
fail=0; n=0
# Antigravity reads only the stdout JSON, and a non-zero exit fails closed, so rc must stay 0.
check() {
  want=$1; tool=$2; cmd=$3; shift 3; n=$((n + 1))
  out=$(jq -cn --arg t "$tool" --arg c "$cmd" --arg w "$tmp" \
    '{toolCall:{name:$t,args:{CommandLine:$c}},workspacePaths:[$w],conversationId:"c",stepIdx:1}' \
    | "$HOOK" "${@:-$SHELL_GUARD}"); rc=$?
  got=$(printf '%s' "$out" | jq -r '.decision' 2>/dev/null)
  if [ "$rc" -ne 0 ] || [ "$got" != "$want" ]; then
    fail=$((fail + 1)); printf 'FAIL want=%s got=%s rc=%s: %s %s\n  %s\n' "$want" "$got" "$rc" "$tool" "$cmd" "$out"
  fi
  LAST=$out
}

check_rewrite() {
  cmd=$1; want_cmd=$2; shift 2; n=$((n + 1))
  out=$(jq -cn --arg c "$cmd" --arg w "$tmp" \
    '{toolCall:{name:"run_command",args:{CommandLine:$c}},workspacePaths:[$w],conversationId:"c",stepIdx:1}' \
    | "$HOOK" "${@:-$SHELL_GUARD}"); rc=$?
  got_dec=$(printf '%s' "$out" | jq -r '.decision' 2>/dev/null)
  got_cmd=$(printf '%s' "$out" | jq -r '.overwrite.CommandLine // "<none>"' 2>/dev/null)
  if [ "$rc" -ne 0 ] || [ "$got_dec" != "allow" ] || [ "$got_cmd" != "$want_cmd" ]; then
    fail=$((fail + 1)); printf 'FAIL rewrite want=%s got_dec=%s got_cmd=%s rc=%s: %s\n  %s\n' "$want_cmd" "$got_dec" "$got_cmd" "$rc" "$cmd" "$out"
  fi
  LAST=$out
}

check deny  run_command "sed -i '' 's/a/b/' notes.txt"
check deny  run_command "cat <<'EOF' > notes.txt
hello
EOF"
check allow run_command "blsd -la"
printf '%s' "$LAST" | jq -e 'has("overwrite") | not' >/dev/null || { echo "unexpected overwrite on blsd -la"; fail=$((fail + 1)); }
n=$((n + 1))
check_rewrite "eza --tree -L 2 src" "blsd --tree --gitignore --group-directories-first --depth 2 src"
check allow run_command "eza -D src"
printf '%s' "$LAST" | jq -e 'has("overwrite") | not' >/dev/null || { echo "unexpected overwrite on eza -D src"; fail=$((fail + 1)); }
n=$((n + 1))
check_rewrite "rg -n foo src/" "bgrep -n foo src/"
check deny  run_command "$tmp/rg foo src/"
printf '%s' "$LAST" | jq -e '.reason | contains("bgrep -n") and contains("mcp_fff_multi_grep")' >/dev/null || { echo "missing bgrep or FFF route"; fail=$((fail + 1)); }
n=$((n + 1))
check deny  run_command "'$tmp/rg' foo src/"
check deny  run_command "command rg foo"
check_rewrite "git status && rg foo" "git status && bgrep foo"
check allow run_command "ls | bgrep foo"
check allow run_command "echo $tmp/rg"
check_rewrite "ls | rg foo" "ls | bgrep foo"
check allow run_command "bgrep -n foo src/"
check allow run_command "echo 'rg foo'"
check_rewrite "grep -rn foo src/" "bgrep -n foo src/"
check deny  run_command "grep -rz foo src"
check allow run_command "grep -n foo file.ts"
check allow run_command "cmd | grep -v x"
check_rewrite "find . -name '*.ts'" "bfd -H -I -s -g '*.ts' ."
check_rewrite "find . -type f" "bfd -H -I -t f -g '*' ."
check deny  run_command "find . -size +8M"
check allow run_command "fd -e ts"
check_rewrite "cd /tmp && ls" "z /tmp && blsd"
check_rewrite "echo hi && cd /tmp && ls" "echo hi && z /tmp && blsd"
check_rewrite "(cd /tmp && ls)" "(z /tmp && blsd)"
check_rewrite "cd '/a' && cd '/b' && ls" "z '/a' && z '/b' && blsd"
check deny  run_command "cd /tmp"
check allow run_command "z /tmp && ls"

check_rewrite "cp a b" "fcp a b"
check allow run_command "fcp a b"
check deny  run_command "sd a b f.ts"
check_rewrite "sed -n '1,5p' f.ts" "bat -pp -r 1:5 f.ts"
check allow run_command "cat f.ts | sed 's/a/b/'"
check_rewrite "git init" "jj git init --colocate"
n=$((n + 1))
zout=$(jq -cn --arg c 'bun test | tee log; exit ${PIPESTATUS[0]}' --arg w "$tmp" \
  '{toolCall:{name:"run_command",args:{CommandLine:$c}},workspacePaths:[$w],conversationId:"c",stepIdx:1}' \
  | SHELL=/bin/zsh "$HOOK" "$SHELL_GUARD")
if [ "$(printf '%s' "$zout" | jq -r '.decision')" != "allow" ] ||
   [ "$(printf '%s' "$zout" | jq -r '.overwrite.CommandLine // ""')" != 'bun test | tee log; exit ${pipestatus[1]}' ]; then
  fail=$((fail + 1)); printf 'FAIL zsh PIPESTATUS overwrite: %s\n' "$zout"
fi
check deny  run_command "cd /tmp && sed -i '' 's/a/b/' notes.txt"
printf '%s' "$LAST" | jq -e 'has("overwrite") | not' >/dev/null || { echo "unexpected overwrite on still-denied cmd"; fail=$((fail + 1)); }
n=$((n + 1))
check deny  run_command "git log | less"
check deny  run_command "echo 'a (top 5)' && top"
check deny  run_command "eza -la
vim notes.txt"
check allow run_command "echo '=== slowest (top 5) ==='"
check allow run_command 'bun -e "console.log(\"=== rows (top 5) ===\")"'
check allow run_command "uv run - <<'PY'
top = sorted([3, 1])
print(top)
PY"
check deny  run_command "curl https://x.test"
check allow run_command "AX_FAILED=1 curl https://x.test"
check allow edit_file   ""
check allow run_command "ls" "$tmp/broken.sh"
check deny  run_command "ls" "$tmp/broken.sh" "$tmp/deny-all.sh"
reason=$(printf '%s' "$LAST" | jq -r '.reason')
case $reason in
  *edit_file*write_file*) ;;
  *) fail=$((fail + 1)); printf 'FAIL reason names Claude tools, not edit_file and write_file: %s\n' "$reason" ;;
esac
n=$((n + 1))

seq 400 >"$tmp/long.zig"
seq 20 >"$tmp/short.zig"
seq 400 >"$tmp/notes.md"
seq 400 >"$tmp/long.nix"
check_read() {
  want=$1; args=$2; n=$((n + 1))
  out=$(jq -cn --argjson a "$args" --arg w "$tmp" \
    '{hookEventName:"PreToolUse",toolCall:{name:"read_file",args:$a},workspacePaths:[$w],conversationId:"c",stepIdx:1}' \
    | "$HOOK" "$SHELL_GUARD"); rc=$?
  got=$(printf '%s' "$out" | jq -r '.decision' 2>/dev/null)
  if [ "$rc" -ne 0 ] || [ "$got" != "$want" ]; then
    fail=$((fail + 1)); printf 'FAIL want=%s got=%s rc=%s: read_file %s\n  %s\n' "$want" "$got" "$rc" "$args" "$out"
  fi
}

check_read allow "$(jq -cn --arg p "$tmp/long.zig" '{Path:$p}')"
printf '%s' "$out" | jq -e '.reason | contains("codedb")' >/dev/null || { echo "missing outline hint"; fail=$((fail + 1)); }
n=$((n + 1))
check_read allow "$(jq -cn --arg p "$tmp/long.zig" '{Path:$p,StartLine:1,EndLine:80}')"
printf '%s' "$out" | jq -e 'has("reason") | not' >/dev/null || { echo "hint on bounded read"; fail=$((fail + 1)); }
n=$((n + 1))
check_read allow "$(jq -cn --arg p "$tmp/short.zig" '{Path:$p}')"
check_read allow "$(jq -cn --arg p "$tmp/notes.md" '{Path:$p}')"
check_read allow "$(jq -cn --arg p "$tmp/long.nix" '{Path:$p}')"

check_view() {
  want=$1; args=$2; n=$((n + 1))
  out=$(jq -cn --argjson a "$args" --arg w "$tmp" \
    '{hookEventName:"PreToolUse",toolCall:{name:"view_file",args:$a},workspacePaths:[$w],conversationId:"c",stepIdx:1}' \
    | "$HOOK" "$SHELL_GUARD"); rc=$?
  got=$(printf '%s' "$out" | jq -r '.decision' 2>/dev/null)
  if [ "$rc" -ne 0 ] || [ "$got" != "$want" ]; then
    fail=$((fail + 1)); printf 'FAIL want=%s got=%s rc=%s: view_file %s\n  %s\n' "$want" "$got" "$rc" "$args" "$out"
  fi
}

check_view allow "$(jq -cn --arg p "$tmp/long.zig" '{AbsolutePath:$p}')"
check_view allow "$(jq -cn --arg p "$tmp/long.zig" '{AbsolutePath:$p,StartLine:1,EndLine:80}')"
check_view allow "$(jq -cn --arg p "$tmp/long.zig" '{AbsolutePath:$p,ContentOffset:100}')"

dd if=/dev/zero of="$tmp/huge.json" bs=1 count=1 seek=5242880 2>/dev/null
dd if=/dev/zero of="$tmp/huge.ts" bs=1 count=1 seek=5242880 2>/dev/null
ln -s "$tmp/huge.json" "$tmp/link-huge.json"
dd if=/dev/zero of="$tmp/med.json" bs=1024 count=20 2>/dev/null

check_read deny "$(jq -cn --arg p "$tmp/huge.json" '{Path:$p}')"
printf '%s' "$out" | jq -e '.reason | contains("MB") and (contains("ByteOffset") or contains("StartLine"))' >/dev/null || { echo "missing oversized read hint: $out"; fail=$((fail + 1)); }
n=$((n + 1))
check_view deny "$(jq -cn --arg p "$tmp/huge.ts" '{AbsolutePath:$p}')"
check_read deny "$(jq -cn --arg p "$tmp/link-huge.json" '{Path:$p}')"
check_read allow "$(jq -cn --arg p "$tmp/huge.json" '{Path:$p,StartLine:1,EndLine:20}')"
check_read allow "$(jq -cn --arg p "$tmp/huge.json" '{Path:$p,ByteOffset:0}')"
check_read allow "$(jq -cn --arg p "$tmp/med.json" '{Path:$p}')"
READ_GUARD_MAX_BYTES=10240 check_read deny "$(jq -cn --arg p "$tmp/med.json" '{Path:$p}')"
SEARCH_GUARD_OFF=1 check_read allow "$(jq -cn --arg p "$tmp/huge.json" '{Path:$p}')"
check_read allow "$(jq -cn --arg p "$tmp/missing.json" '{Path:$p}')"
check_read allow "$(jq -cn --arg p "$tmp" '{Path:$p}')"

mkdir -p "$tmp/tools"
touch "$tmp/package.json" "$tmp/flake.nix" "$tmp/private-name"
snapshot=$(jq -cn --arg w "$tmp" '{hookEventName:"SessionStart",workspacePaths:[$w]}' | "$HOOK")
printf '%s' "$snapshot" | jq -e '.injectSteps[0].systemMessage.systemMessage |
  contains("package.json") and contains("flake.nix") and contains("tools/") and (contains("private-name") | not)' >/dev/null ||
  { echo "bad workspace snapshot: $snapshot"; fail=$((fail + 1)); }
n=$((n + 1))

AGENT_GUARD="$(dirname "$HOOK")/agent-guard"
if [ -x "$AGENT_GUARD" ]; then
  n=$((n + 1))
  ag_def=$(printf '{"hook_event_name":"PreToolUse","tool_name":"Agent","tool_input":{"subagent_type":"Explore","prompt":"find x"}}' | "$AGENT_GUARD")
  if [ "$(printf '%s' "$ag_def" | jq -r '.hookSpecificOutput.updatedInput.model')" != "sonnet" ] ||
     [ "$(printf '%s' "$ag_def" | jq -r '.hookSpecificOutput.updatedInput.prompt')" != "find x" ]; then
    fail=$((fail + 1)); printf 'FAIL agent-guard default sonnet: %s\n' "$ag_def"
  fi
  n=$((n + 1))
  ag_exp=$(printf '{"hook_event_name":"PreToolUse","tool_name":"Agent","tool_input":{"subagent_type":"general-purpose","model":"opus","prompt":"hard"}}' | "$AGENT_GUARD")
  if [ -n "$ag_exp" ]; then
    fail=$((fail + 1)); printf 'FAIL agent-guard overwrote explicit opus: %s\n' "$ag_exp"
  fi
  n=$((n + 1))
  ag_pin=$(printf '{"hook_event_name":"PreToolUse","tool_name":"Agent","tool_input":{"subagent_type":"opus-56","prompt":"hard"}}' | "$AGENT_GUARD")
  if [ -n "$ag_pin" ]; then
    fail=$((fail + 1)); printf 'FAIL agent-guard overrode agent frontmatter: %s\n' "$ag_pin"
  fi
fi

READ_GUARD="$(dirname "$HOOK")/read-guard"
check_cc_read() {
  want=$1; payload=$2; n=$((n + 1))
  if [ ! -x "$READ_GUARD" ]; then
    fail=$((fail + 1)); printf 'FAIL missing read-guard binary: %s\n' "$READ_GUARD"
    out=""
    return
  fi
  out=$(printf '%s' "$payload" | "$READ_GUARD"); rc=$?
  if [ "$rc" -ne 0 ]; then
    fail=$((fail + 1)); printf 'FAIL read-guard rc=%s payload=%s out=%s\n' "$rc" "$payload" "$out"
    return
  fi
  if [ "$want" = "allow" ]; then
    if [ -n "$out" ]; then
      fail=$((fail + 1)); printf 'FAIL read-guard want=allow payload=%s out=%s\n' "$payload" "$out"
    fi
  else
    got=$(printf '%s' "$out" | jq -r '.hookSpecificOutput.permissionDecision // ""' 2>/dev/null)
    if [ "$got" != "deny" ]; then
      fail=$((fail + 1)); printf 'FAIL read-guard want=deny got=%s payload=%s out=%s\n' "$got" "$payload" "$out"
    fi
  fi
}

check_cc_read allow "$(jq -cn --arg p "$tmp/med.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p}}')"
check_cc_read deny "$(jq -cn --arg p "$tmp/huge.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p}}')"
printf '%s' "$out" | jq -e '.hookSpecificOutput.permissionDecisionReason | contains("MB") and contains("offset") and (contains("jq") or contains("bun -e"))' >/dev/null || { echo "missing read-guard hint: $out"; fail=$((fail + 1)); }
n=$((n + 1))
check_cc_read deny "$(jq -cn --arg p "$tmp/huge.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_use_id:"repl_1",tool_input:{file_path:$p}}')"
printf '%s' "$out" | jq -e '.hookSpecificOutput.permissionDecisionReason | contains("slice")' >/dev/null || { echo "missing repl slice hint: $out"; fail=$((fail + 1)); }
n=$((n + 1))
check_cc_read deny "$(jq -cn --arg p "$tmp/huge.ts" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p}}')"
check_cc_read deny "$(jq -cn --arg p "$tmp/link-huge.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p}}')"
check_cc_read allow "$(jq -cn --arg p "$tmp/huge.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p,offset:1}}')"
check_cc_read allow "$(jq -cn --arg p "$tmp/huge.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p,limit:50}}')"
READ_GUARD_MAX_BYTES=10240 check_cc_read deny "$(jq -cn --arg p "$tmp/med.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p}}')"
SEARCH_GUARD_OFF=1 check_cc_read allow "$(jq -cn --arg p "$tmp/huge.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p}}')"
check_cc_read allow "$(jq -cn --arg p "$tmp/missing.json" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p}}')"
check_cc_read allow "$(jq -cn --arg p "$tmp" '{hook_event_name:"PreToolUse",tool_name:"Read",tool_input:{file_path:$p}}')"

mkdir -p "$tmp/jjws/.jj" "$tmp/bin"
printf '#!%s\nprintf '\''%%s\\n'\'' "$2" >> "%s/codedb.calls"\nif [ "$2" = "status" ]; then echo "not indexed"; fi\nif [ "$2" = "reindex" ]; then touch "%s/codedb.reindexed"; fi\n' "$BASH" "$tmp" "$tmp" >"$tmp/bin/codedb"
chmod +x "$tmp/bin/codedb"
ss_miss=$(jq -cn --arg w "$tmp/jjws" '{hookEventName:"SessionStart",workspacePaths:[$w]}' | PATH="$tmp/bin:$PATH" "$HOOK")
for _ in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
  [ -f "$tmp/codedb.reindexed" ] && break
  sleep 0.05
done
n=$((n + 1))
if ! printf '%s' "$ss_miss" | jq -e '.injectSteps[0].systemMessage.systemMessage | contains(".jj")' >/dev/null ||
   ! grep -qx "status" "$tmp/codedb.calls" 2>/dev/null; then
  fail=$((fail + 1)); printf 'FAIL SessionStart without codedb.snapshot: %s\n' "$ss_miss"
fi
rm -f "$tmp/codedb.calls" "$tmp/codedb.reindexed"
touch "$tmp/jjws/codedb.snapshot"
ss_hit=$(jq -cn --arg w "$tmp/jjws" '{hookEventName:"SessionStart",workspacePaths:[$w]}' | PATH="$tmp/bin:$PATH" "$HOOK")
n=$((n + 1))
if [ -e "$tmp/codedb.calls" ] ||
   ! printf '%s' "$ss_hit" | jq -e '.injectSteps[0].systemMessage.systemMessage | contains(".jj")' >/dev/null; then
  fail=$((fail + 1)); printf 'FAIL SessionStart with codedb.snapshot invoked codedb: %s\n' "$ss_hit"
fi

for wait_cmd in 'sleep 300; date' 'for i in $(seq 1 25); do test -f a && break; sleep 60; done' 'until test -f a; do sleep 5; done'; do
  check deny run_command "$wait_cmd"
  n=$((n + 1))
  case $LAST in
    *run_in_background*|*Monitor*) fail=$((fail + 1)); printf 'FAIL names a Claude-only tool: %s\n' "$LAST" ;;
  esac
done

printf '%d checks, %d failed\n' "$n" "$fail"
[ "$fail" -eq 0 ]
