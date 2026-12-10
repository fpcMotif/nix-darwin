#!/bin/bash
HOOK=${1:-$(dirname "$0")/../../../../result/bin/pr-body-guard}
unset PR_BODY_GUARD_OFF
fail=0; n=0
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
printf '## Summary\n\nx\n\n## Evidence\n\ny\n\n## Merge Danger\n\n**Door:** two-way\n' > "$dir/good.md"
printf '## Summary\n\nx\n\n## Checks\n\ny\n' > "$dir/bad.md"

check() {
  want=$1; cmd=$2; n=$((n + 1))
  input=$(jq -nc --arg c "$cmd" --arg d "$dir" '{tool_name:"Bash",cwd:$d,tool_input:{command:$c}}')
  out=$(printf '%s' "$input" | "$HOOK" 2>&1 >/dev/null); rc=$?
  got=allow; [ "$rc" -eq 2 ] && got=deny
  if [ "$got" != "$want" ]; then fail=$((fail + 1)); printf 'FAIL want=%s got=%s rc=%s: %s\n  %s\n' "$want" "$got" "$rc" "$cmd" "$out"; fi
}

check deny  "jj pr feat -F $dir/bad.md"
check deny  "z ~/repo && jj pr feat -r abc -B main -t 'T' -F $dir/bad.md 2>&1 | tail -4"
check deny  "SP=$dir && jj pr feat -F \$SP/bad.md"
check deny  "SP=$dir; jj pr feat -F \"\${SP}/bad.md\""
check deny  "nix run .#martin.jj-pr -- feat -m 'x' -F $dir/bad.md --land"
check deny  "gh pr create -R o/r --title T --body-file $dir/bad.md"
check deny  "gh pr edit 12 -R o/r --body-file=$dir/bad.md"
check deny  "jj pr feat -F $dir/missing.md"
check deny  "jj pr feat -F bad.md"
check deny  "gh pr create -R o/r --title T --body 'no template'"
check allow "jj pr feat -F $dir/good.md"
check allow "SP=$dir && jj pr feat -F \$SP/good.md --land"
check allow "jj pr feat -F good.md"
check allow "gh pr create -R o/r --title T -F $dir/good.md"
check allow "jj pr feat"
check allow "jj pr feat -n -F $dir/bad.md"
check allow "jj pr --help"
check allow "gh pr view 12 -R o/r --json body"
check allow "rg -n 'jj pr' docs"
check allow 'not json'
PR_BODY_GUARD_OFF=1 check allow "jj pr feat -F $dir/bad.md"
check deny "PR_BODY_GUARD_OFF=1 jj pr feat -F $dir/bad.md"
n=$((n + 1))
deny_msg=$(jq -nc --arg c "jj pr feat -F $dir/bad.md" --arg d "$dir" '{tool_name:"Bash",cwd:$d,tool_input:{command:$c}}' | "$HOOK" 2>&1 >/dev/null)
if printf '%s' "$deny_msg" | grep -q 'PR_BODY_GUARD_OFF'; then
  fail=$((fail + 1)); printf 'FAIL deny message still advertises PR_BODY_GUARD_OFF: %s\n' "$deny_msg"
fi

printf '%s/%s rows passed\n' "$((n - fail))" "$n"
[ "$fail" -eq 0 ]
