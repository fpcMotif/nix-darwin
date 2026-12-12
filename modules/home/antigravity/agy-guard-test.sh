#!/bin/bash
# The nix check runs the hooks from the store, so it passes their paths in.
HOOK=${1:-$(dirname "$0")/../../../../result/bin/agy-guard}
SHELL_GUARD=${2:-$(dirname "$0")/../../../../result/bin/shell-guard}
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

check deny  run_command "sed -i '' 's/a/b/' notes.txt"
check deny  run_command "cat <<'EOF' > notes.txt
hello
EOF"
check allow run_command "ls -la"
check deny  run_command "rg -n foo src/"
printf '%s' "$LAST" | jq -e '.reason | contains("bgrep -n") and contains("mcp_fff_multi_grep")' >/dev/null || { echo "missing bgrep or FFF route"; fail=$((fail + 1)); }
n=$((n + 1))
check deny  run_command "/opt/homebrew/bin/rg foo src/"
check deny  run_command "'/opt/homebrew/bin/rg' foo src/"
check deny  run_command "command rg foo"
check deny  run_command "git status && rg foo"
check allow run_command "ls | bgrep foo"
check allow run_command "echo /opt/homebrew/bin/rg"
check deny  run_command "ls | rg foo"
check allow run_command "bgrep -n foo src/"
check allow run_command "echo 'rg foo'"
# Antigravity gets a denial where Claude gets a silent rewrite, so every tool
# the rewrites cover needs its deny row here too.
check deny  run_command "grep -rn foo src/"
check deny  run_command "grep -rz foo src"
check allow run_command "grep -n foo file.ts"
check allow run_command "cmd | grep -v x"
check deny  run_command "find . -name '*.ts'"
check allow run_command "fd -e ts"
check deny  run_command "cd /tmp && ls"
check allow run_command "z /tmp && ls"
check deny  run_command "cp a b"
check allow run_command "fcp a b"
check deny  run_command "sd a b f.ts"
check deny  run_command "sed -n '1,5p' f.ts"
check allow run_command "cat f.ts | sed 's/a/b/'"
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

touch "$tmp/package.json" "$tmp/flake.nix" "$tmp/private-name"
snapshot=$(jq -cn --arg w "$tmp" '{hookEventName:"SessionStart",workspacePaths:[$w]}' | "$HOOK")
printf '%s' "$snapshot" | jq -e '.injectSteps[0].systemMessage.systemMessage |
  contains("package.json") and contains("flake.nix") and (contains("private-name") | not)' >/dev/null ||
  { echo "bad workspace snapshot"; fail=$((fail + 1)); }
n=$((n + 1))
printf '%d checks, %d failed\n' "$n" "$fail"
[ "$fail" -eq 0 ]
