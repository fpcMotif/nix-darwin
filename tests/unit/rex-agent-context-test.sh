#!/usr/bin/env bash
set -euo pipefail

reconcile=$1
hook=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fail() {
  printf 'FAIL %s\n' "$1" >&2
  exit 1
}

mkdir -p "$work/bin" "$work/home/.claude"
printf '#!%s\nprintf "rex %%s\\n" "$*"\n' "$(command -v bash)" >"$work/bin/rex"
chmod +x "$work/bin/rex"

run_hook() {
  env -u CLAUDE_CODE_ENTRYPOINT PATH="$work/bin:$PATH" REX_BLOCK=block:test "$@" "$(command -v bash)" "$hook"
}

[ -z "$(run_hook CLAUDE_CODE_ENTRYPOINT=claude-desktop)" ] || fail "desktop session got Rex context"
[[ "$(run_hook CLAUDE_CODE_ENTRYPOINT=cli)" == *"session-start --agent claude" ]] || fail "terminal session lost Rex context"
[[ "$(run_hook)" == *"session-start --agent claude" ]] || fail "unset entrypoint lost Rex context"

settings="$work/home/.claude/settings.json"
cat >"$settings" <<'JSON'
{"hooks":{"SessionStart":[
  {"matcher":"compact","hooks":[{"type":"command","command":"/bin/sh -c 'keep me'"}]},
  {"hooks":[{"type":"command","command":"/bin/sh -c 'rex __internal session-start --agent claude 2>/dev/null || true'","timeout":5}]},
  {"hooks":[{"type":"command","command":"/bin/sh -c 'rex __internal session-start --agent claude --feature-session-naming=false 2>/dev/null || true'","timeout":5}]}
]}}
JSON
"$reconcile" "$work/home"
jq -e --arg keep "/bin/sh -c 'keep me'" '[.hooks.SessionStart[].hooks[].command] == [$keep, "$HOME/.claude/hooks/rex-context"]' "$settings" >/dev/null \
  || fail "Rex hooks did not reconcile: $(jq -c .hooks.SessionStart "$settings")"

cp "$settings" "$work/before"
"$reconcile" "$work/home"
cmp -s "$work/before" "$settings" || fail "second switch rewrote settings"

printf 'PASS rex-agent-context\n'
