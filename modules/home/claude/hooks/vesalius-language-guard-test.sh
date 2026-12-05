#!/bin/bash
HOOK=${1:-$(dirname "$0")/../../../../result/bin/vesalius-language-guard}
unset VESALIUS_LANGUAGE_GUARD_OFF
fail=0; n=0
check() {
  want=$1; input=$2; n=$((n + 1))
  out=$(printf '%s' "$input" | "$HOOK" 2>&1 >/dev/null); rc=$?
  got=allow; [ "$rc" -eq 2 ] && got=deny
  if [ "$got" != "$want" ]; then fail=$((fail + 1)); printf 'FAIL want=%s got=%s rc=%s: %s\n  %s\n' "$want" "$got" "$rc" "$input" "$out"; fi
}

check deny  '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"core/src/search.zig"}}'
check deny  '{"tool_name":"mcp__vesalius__usages","cwd":"/r","tool_input":{"target":"src/main.rs#Config"}}'
check deny  '{"tool_name":"mcp__vesalius__usages","cwd":"/r","tool_input":{"target":"cmd/server.go:42"}}'
check deny  '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"lib/parse.c"}}'
check deny  '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"include/parse.h"}}'
check deny  '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"tools/run.py"}}'
check deny  '{"tool_name":"mcp__vesalius__feature_map","cwd":"/r","tool_input":{"question":"where is search","focus":"app/src/search.zig"}}'
check deny  '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"CORE/SRC/INDEX.ZIG"}}'
check allow '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"src/app.ts"}}'
check allow '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"Sources/App/View.swift"}}'
check allow '{"tool_name":"mcp__vesalius__usages","cwd":"/r","tool_input":{"target":"Catalog.query"}}'
check allow '{"tool_name":"mcp__vesalius__usages","cwd":"/r","tool_input":{"target":"src/config.go.ts"}}'
check allow '{"tool_name":"mcp__vesalius__feature_map","cwd":"/r","tool_input":{"question":"how is search.zig parsed"}}'
check allow '{"tool_name":"mcp__vesalius__architecture","cwd":"/r","tool_input":{}}'
check allow 'not json'
VESALIUS_LANGUAGE_GUARD_OFF=1 check allow '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"a.zig"}}'

out=$(printf '%s' '{"tool_name":"mcp__vesalius__outline","cwd":"/r","tool_input":{"target":"core/src/search.zig"}}' | "$HOOK" 2>&1 >/dev/null)
n=$((n + 1))
case $out in *"codedb /r outline core/src/search.zig"*) ;; *) fail=$((fail + 1)); printf 'FAIL message lacks the codedb command: %s\n' "$out" ;; esac

printf '%s/%s rows passed\n' "$((n - fail))" "$n"
[ "$fail" -eq 0 ]
