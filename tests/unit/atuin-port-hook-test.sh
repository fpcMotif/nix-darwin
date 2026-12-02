#!/usr/bin/env bash
set -euo pipefail

hook=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export HOME=$work/home ATUIN_HOME=$work/atuin ATUIN_PORT_STATE=$work/state
mkdir -p "$HOME" "$work/repo"
export ATUIN_SESSION=0195a1b2c3d4e5f60718293a4b5c6d7e

fail() { echo "FAIL: $1" >&2; exit 1; }

entries() {
  atuin search --author "$1" --format '{exit}|{directory}|{command}' -- '' | sort
}

out=$("$hook" agy <<JSON
{"hookEventName":"PreToolUse","conversationId":"c1","cwd":"/","toolCall":{"id":"t1","name":"run_command","args":{"CommandLine":"make test","Cwd":"$work/repo"}}}
JSON
)
[[ $out == '{"decision":"allow"}' ]] || fail "agy pre replied '$out'"
out=$("$hook" agy <<JSON
{"hookEventName":"PostToolUse","conversationId":"c1","toolCall":{"id":"t1","name":"run_command","args":{"CommandLine":"make test"}},"error":"exit status 2"}
JSON
)
[[ $out == '{}' ]] || fail "agy post replied '$out'"
[[ $(entries agy) == "2|$work/repo|make test" ]] || fail "agy entry: $(entries agy)"

"$hook" droid <<JSON
{"hook_event_name":"PreToolUse","session_id":"s1","cwd":"$work/repo","tool_name":"Execute","tool_input":{"command":"ls"}}
JSON
"$hook" droid <<JSON
{"hook_event_name":"PostToolUse","session_id":"s1","cwd":"$work/repo","tool_name":"Execute","tool_input":{"command":"ls"},"tool_response":"a\nb\n[Process exited with code 0]"}
JSON
"$hook" droid <<JSON
{"hook_event_name":"PreToolUse","session_id":"s1","cwd":"$work/repo","tool_name":"Execute","tool_input":{"command":"false"}}
JSON
"$hook" droid <<JSON
{"hook_event_name":"SessionEnd","session_id":"s1","cwd":"$work/repo"}
JSON
expected=$(printf '%s\n' "0|$work/repo|ls" "1|$work/repo|false" | sort)
[[ $(entries droid) == "$expected" ]] || fail "droid entries: $(entries droid)"

"$hook" cursor <<JSON
{"hook_event_name":"preToolUse","conversation_id":"k1","tool_use_id":"u1","tool_name":"Shell","tool_input":{"command":"bun test","working_directory":"$work/repo"}}
JSON
"$hook" cursor <<JSON
{"hook_event_name":"postToolUse","conversation_id":"k1","tool_use_id":"u1","tool_name":"Shell","tool_input":{"command":"bun test"},"tool_output":"{\"exitCode\":3,\"stdout\":\"\"}","duration":5}
JSON
"$hook" cursor <<JSON
{"hook_event_name":"preToolUse","conversation_id":"k1","tool_use_id":"u2","tool_name":"Shell","tool_input":{"command":"sleep 99","working_directory":"$work/repo"}}
JSON
"$hook" cursor <<JSON
{"hook_event_name":"postToolUseFailure","conversation_id":"k1","tool_use_id":"u2","tool_name":"Shell","failure_type":"timeout"}
JSON
expected=$(printf '%s\n' "3|$work/repo|bun test" "124|$work/repo|sleep 99" | sort)
[[ $(entries cursor) == "$expected" ]] || fail "cursor entries: $(entries cursor)"

"$hook" crush <<JSON
{"hook_event_name":"PreToolUse","session_id":"r1","cwd":"$work/repo","tool_name":"bash","tool_use_id":"b1","tool_input":{"command":"go test ./..."}}
JSON
"$hook" crush <<JSON
{"hook_event_name":"PostToolUse","session_id":"r1","cwd":"$work/repo","tool_name":"bash","tool_use_id":"b1","tool_input":{"command":"go test ./..."},"tool_response":"FAIL\n\nExit code 1"}
JSON
"$hook" crush <<JSON
{"hook_event_name":"PreToolUse","session_id":"r1","cwd":"$work/repo","tool_name":"bash","tool_use_id":"b2","tool_input":{"command":"pwd"}}
JSON
"$hook" crush <<JSON
{"hook_event_name":"PostToolUse","session_id":"r1","cwd":"$work/repo","tool_name":"bash","tool_use_id":"b2","tool_input":{"command":"pwd"},"tool_response":"$work/repo"}
JSON
expected=$(printf '%s\n' "1|$work/repo|go test ./..." "0|$work/repo|pwd" | sort)
[[ $(entries crush) == "$expected" ]] || fail "crush entries: $(entries crush)"

[[ -z $(atuin search --author '$all-user' --format '{command}' -- '') ]] || fail "port entries leaked into the human filter"
[[ -z $(find "$ATUIN_PORT_STATE" -type f) ]] || fail "open state left behind: $(find "$ATUIN_PORT_STATE" -type f)"

echo "PASS unit-atuin-port-hook"
