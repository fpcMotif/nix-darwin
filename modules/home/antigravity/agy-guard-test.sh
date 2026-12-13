#!/bin/bash
# The nix check runs the hooks from the store, so it passes their paths in.
HOOK=${1:-$(dirname "$0")/../../../../result/bin/agy-guard}
SHELL_GUARD=${2:-$(dirname "$0")/../../../../result/bin/shell-guard}
FFF_PROXY=${3:-$(dirname "$HOOK")/fff-mcp-agy}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
printf '#!/bin/bash\nexit 1\n' >"$tmp/broken.sh"
printf '#!/bin/bash\necho "no ls here: use the Edit tool or the Write tool" >&2; exit 2\n' >"$tmp/deny-all.sh"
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
check allow run_command "ls -la"
printf '%s' "$LAST" | jq -e 'has("overwrite") | not' >/dev/null || { echo "unexpected overwrite on ls -la"; fail=$((fail + 1)); }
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
check_rewrite "find . -name '*.ts'" "fd -H -I -g '*.ts' ."
check deny  run_command "find . -type f"
check allow run_command "fd -e ts"
check_rewrite "cd /tmp && ls" "z /tmp && ls"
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
fi

mkdir -p "$tmp/jjws/.jj" "$tmp/bin"
printf '#!/usr/bin/env bash\nprintf '\''%%s\\n'\'' "$2" >> "%s/codedb.calls"\nif [ "$2" = "status" ]; then echo "not indexed"; fi\nif [ "$2" = "reindex" ]; then touch "%s/codedb.reindexed"; fi\n' "$tmp" "$tmp" >"$tmp/bin/codedb"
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

if [ -x "$FFF_PROXY" ]; then
  mkdir -p "$tmp/fakehome" "$tmp/ws" "$tmp/ws space" "$tmp/ffflog"
  printf '#!/usr/bin/env bash\nprintf '\''%%s\\n'\'' "$(pwd -P)" > "%s/cwd"\nprintf '\''%%s\\n'\'' "$*" > "%s/args"\n: > "%s/stdin"\nwhile IFS= read -r line; do\n  printf '\''%%s\\n'\'' "$line" >> "%s/stdin"\n  if printf '\''%%s'\'' "$line" | jq -e '\''.method == "initialize"'\'' >/dev/null 2>&1; then\n    id=$(printf '\''%%s'\'' "$line" | jq -c '\''.id'\'')\n    printf '\''{"jsonrpc":"2.0","id":%%s,"result":{"protocolVersion":"2025-11-25","capabilities":{"tools":{}},"serverInfo":{"name":"fff","version":"0.11.0"}}}\\n'\'' "$id"\n  elif printf '\''%%s'\'' "$line" | jq -e '\''.id != null'\'' >/dev/null 2>&1; then\n    id=$(printf '\''%%s'\'' "$line" | jq -c '\''.id'\'')\n    printf '\''{"jsonrpc":"2.0","id":%%s,"result":{"cwd":%%s}}\\n'\'' "$id" "$(jq -Rn --arg d "$(pwd -P)" '\''$d'\'')"\n  fi\ndone\n' "$tmp/ffflog" "$tmp/ffflog" "$tmp/ffflog" "$tmp/ffflog" >"$tmp/fake-fff-mcp"
  chmod +x "$tmp/fake-fff-mcp"

  ws_real=$(cd "$tmp/ws" && pwd -P)
  ws_space_real=$(cd "$tmp/ws space" && pwd -P)
  home_real=$(cd "$tmp/fakehome" && pwd -P)

  n=$((n + 1))
  out_fast=$(cd "$tmp/ws" && printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}\n' | HOME="$tmp/fakehome" "$FFF_PROXY" "$tmp/fake-fff-mcp" --no-update-check)
  if [ "$(cat "$tmp/ffflog/cwd")" != "$ws_real" ] ||
     [ "$(cat "$tmp/ffflog/args")" != "--no-update-check" ] ||
     ! printf '%s' "$out_fast" | jq -e '.id == 1 and .result.serverInfo.version == "0.11.0"' >/dev/null; then
    fail=$((fail + 1)); printf 'FAIL fff-mcp-agy fast path: %s\n' "$out_fast"
  fi

  n=$((n + 1))
  out_uri=$(cd / && printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","rootUri":"file://%s/ws%%20space","capabilities":{}}}\n{"jsonrpc":"2.0","id":2,"method":"tools/list"}\n' "$tmp" | HOME="$tmp/fakehome" "$FFF_PROXY" "$tmp/fake-fff-mcp" --no-update-check)
  if [ "$(cat "$tmp/ffflog/cwd")" != "$ws_space_real" ] ||
     ! printf '%s' "$out_uri" | jq -se 'length == 2 and .[0].id == 1 and .[1].id == 2 and .[1].result.cwd == "'"$ws_space_real"'"' >/dev/null; then
    fail=$((fail + 1)); printf 'FAIL fff-mcp-agy rootUri from /: %s\n' "$out_uri"
  fi

  n=$((n + 1))
  out_home=$(cd "$tmp/fakehome" && printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"rootUri":"file://%s"}}\n' "$ws_real" | HOME="$tmp/fakehome" "$FFF_PROXY" "$tmp/fake-fff-mcp" --no-update-check)
  if [ "$(cat "$tmp/ffflog/cwd")" != "$ws_real" ]; then
    fail=$((fail + 1)); printf 'FAIL fff-mcp-agy from HOME: %s\n' "$out_home"
  fi

  n=$((n + 1))
  mkfifo "$tmp/c2s" "$tmp/s2c"
  (cd / && HOME="$tmp/fakehome" "$FFF_PROXY" "$tmp/fake-fff-mcp" --no-update-check <"$tmp/c2s" >"$tmp/s2c") &
  srv_pid=$!
  exec 3>"$tmp/c2s" 4<"$tmp/s2c"
  printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{"roots":{"listChanged":true}}}}\n' >&3
  IFS= read -r hs_l1 <&4
  printf '{"jsonrpc":"2.0","method":"notifications/initialized"}\n' >&3
  IFS= read -r hs_l2 <&4
  printf '{"jsonrpc":"2.0","id":"fff-agy-roots","result":{"roots":[{"uri":"file://%s"}]}}\n' "$ws_real" >&3
  printf '{"jsonrpc":"2.0","id":7,"method":"tools/list"}\n' >&3
  exec 3>&-
  hs_rest=$(cat <&4)
  exec 4<&-
  wait "$srv_pid"; hs_rc=$?
  if [ "$hs_rc" -ne 0 ] ||
     [ "$(cat "$tmp/ffflog/cwd")" != "$ws_real" ] ||
     ! printf '%s' "$hs_l1" | jq -e '.id == 1 and .result.serverInfo.version == "0.11.1"' >/dev/null ||
     ! printf '%s' "$hs_l2" | jq -e '.id == "fff-agy-roots" and .method == "roots/list"' >/dev/null ||
     ! printf '%s' "$hs_rest" | jq -se 'length == 1 and .[0].id == 7 and .[0].result.cwd == "'"$ws_real"'"' >/dev/null; then
    fail=$((fail + 1)); printf 'FAIL fff-mcp-agy roots handshake rc=%s l1=%s l2=%s rest=%s\n' "$hs_rc" "$hs_l1" "$hs_l2" "$hs_rest"
  fi

  n=$((n + 1))
  out_empty=$(cd / && printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"capabilities":{}}}\n{"jsonrpc":"2.0","id":2,"method":"tools/list"}\n' | HOME="$tmp/fakehome" "$FFF_PROXY" "$tmp/fake-fff-mcp" --no-update-check)
  empty_cwd=$(cat "$tmp/ffflog/cwd")
  case $empty_cwd in
    /|"$home_real") fail=$((fail + 1)); printf 'FAIL fff-mcp-agy empty fallback stayed at %s\n' "$empty_cwd" ;;
    *fff-agy-empty-*) ;;
    *) fail=$((fail + 1)); printf 'FAIL fff-mcp-agy empty fallback unexpected cwd: %s (%s)\n' "$empty_cwd" "$out_empty" ;;
  esac
fi

printf '%d checks, %d failed\n' "$n" "$fail"
[ "$fail" -eq 0 ]
