#!/bin/bash
HOOK=${1:-$(dirname "$0")/../../../../result/bin/repl-guard}
unset REPL_GUARD_OFF
fail=0; n=0

check() {
  want=$1; code=$2; tool=${3:-REPL}; evt=${4:-PreToolUse}; n=$((n + 1))
  out=$(jq -cn --arg c "$code" --arg t "$tool" --arg e "$evt" \
    '{hook_event_name:$e,tool_name:$t,tool_input:{code:$c}}' | "$HOOK" 2>&1); rc=$?
  got=allow
  if printf '%s' "$out" | jq -e '.hookSpecificOutput.permissionDecision == "deny"' >/dev/null 2>&1; then
    got=deny
  fi
  if [ "$rc" -ne 0 ] || [ "$got" != "$want" ]; then
    fail=$((fail + 1))
    printf 'FAIL want=%s got=%s rc=%s: %s\n  %s\n' "$want" "$got" "$rc" "$code" "$out"
  fi
  LAST=$out
}

check deny  'globalThis.srv = await $`bun server.ts`.cwd(ws).env({ PORT: "4311" }).timeout(3000).nothrow();'
check deny  'self.log(await $`jj log --no-pager -n 5`.cwd(ws).timeout(15000).nothrow().text());'
check deny  'await $(cmd).cwd(dir);'
check deny  'await $`ls`.nothrow().cwd(ws);'
check deny  'await $`ls`.cwd ( ws );'
check deny  'const s = `outer ${$`x`.cwd(ws)}`;'

check allow 'const d = process.cwd();'
check allow 'Bun.spawn(["ls"], { cwd: ws });'
check allow 'const s = ".cwd(ws)";'
check allow "const s = '.cwd(ws)';"
check allow '// await $`ls`.cwd(ws)'
check allow '/* await $`ls`.cwd(ws) */'
check allow 'const s = `await $` + "`ls`.cwd(ws)";'
check allow 'const re = /\.cwd\(/;'
check deny  'const t = s.replace(/'\''/g, ""); await $`ls`.cwd(ws);'
check allow 'const t = s.replace(/'\''/g, ".cwd(ws)");'

check deny  'await $`cd /tmp && ls`;'
check deny  'await $`cd ${ws} && jj st`;'
check deny  'await $`(cd ${ws} && make)`;'
check deny  'await $`echo hi && cd /tmp && ls`;'
check deny  'await $("cd /tmp && ls");'
check deny  "await \$('cd /tmp && ls');"
check deny  'await $`cd /tmp`;'
check deny  'await $`FOO=1 cd /tmp && ls`;'

check allow 'await $`sh -c '\''cd /tmp && ls'\''`;'
check allow 'await $`echo "cd /tmp && ls"`;'
check allow 'await $`bgrep -n '\''cd /tmp'\'' docs/`;'
check allow 'await $`cd -P /tmp && pwd`;'
check allow 'await $`command -v cd`;'
check allow $'await $`# cd /tmp\n(z ${ws} && pwd)`;'

check deny  'await $`z ${ws} && jj st`;'
check deny  'await $`z /tmp && make`;'
check deny  'await $`echo hi && z /tmp && ls`;'
check deny  'await $`{ z /tmp && make; }`;'
check deny  'await $("z /tmp && make");'
check deny  'await $`(z /tmp && make) && z /var && test`;'
check deny  'await $`if true; then z /tmp; fi`;'

check allow 'await $`(z ${ws} && jj st)`;'
check allow 'await $`(z ${ws} && PORT=4311 bun server.ts)`;'
check allow 'await $`(z ${ws} && make) && (z ${ws2} && test)`;'
check allow 'await $`D=$(z /tmp && pwd -P)`;'
check allow 'await $`jj -R ${ws} log --no-pager -n 5`;'
check allow 'await $`git -C ${ws} status`;'
check allow 'await $`bun --cwd ${ws} server.ts`;'
check allow 'await $`eza -la ${ws}`;'
check allow 'await $`echo z /tmp`;'
check allow 'await $`z --help`;'
check allow 'const a = obj.$`z /tmp`;'
check allow 'const b = foo$`z /tmp`;'

n=$((n + 1))
off_out=$(jq -cn '{hook_event_name:"PreToolUse",tool_name:"REPL",tool_input:{code:"await $`ls`.cwd(ws);"}}' | REPL_GUARD_OFF=1 "$HOOK"); rc=$?
[ "$rc" -eq 0 ] && [ -z "$off_out" ] || { fail=$((fail + 1)); printf 'FAIL off switch rc=%s: %s\n' "$rc" "$off_out"; }

check allow 'await $`ls`.cwd(ws);' Bash PreToolUse
check allow 'await $`ls`.cwd(ws);' REPL PostToolUse

n=$((n + 1))
bad_out=$(printf 'not json' | "$HOOK"); rc=$?
[ "$rc" -eq 0 ] && [ -z "$bad_out" ] || { fail=$((fail + 1)); printf 'FAIL bad input rc=%s: %s\n' "$rc" "$bad_out"; }

printf '%s/%s rows passed\n' "$((n - fail))" "$n"
[ "$fail" -eq 0 ]
