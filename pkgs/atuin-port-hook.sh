harness=${1:?usage: atuin-port-hook agy|droid|cursor|crush}
payload=$(cat)
state_root=${ATUIN_PORT_STATE:-${XDG_STATE_HOME:-$HOME/.local/state}/atuin-port}

digest() { printf '%s' "$1" | sha256sum | cut -c1-32; }

field() { jq -r "$1 // empty" <<<"$payload"; }

reply() {
  case $harness:$1 in
    agy:pre) printf '{"decision":"allow"}\n' ;;
    agy:post) printf '{}\n' ;;
  esac
}

parse() {
  case $harness in
    agy)
      event=$(field .hookEventName)
      conversation=$(field .conversationId)
      command=$(field .toolCall.args.CommandLine)
      cwd=$(field '.toolCall.args.Cwd // .cwd')
      key="$conversation:$(field .toolCall.id)"
      case $event in
        PreToolUse) phase=pre ;;
        PostToolUse) phase=post ;;
        *) phase=other ;;
      esac
      error=$(field .error)
      if [[ -z $error ]]; then exit_code=0
      elif [[ $error =~ exit\ status\ ([0-9]+) ]]; then exit_code=${BASH_REMATCH[1]}
      else exit_code=1; fi
      duration=
      ;;
    droid)
      event=$(field .hook_event_name)
      conversation=$(field .session_id)
      command=$(field .tool_input.command)
      cwd=$(field .cwd)
      key="$conversation:$(digest "$command")"
      case $event in
        PreToolUse) phase=pre ;;
        PostToolUse) phase=post ;;
        SessionEnd) phase=end ;;
        *) phase=other ;;
      esac
      response=$(jq -r '.tool_response | if type == "string" then . else tojson end' <<<"$payload")
      if [[ $response =~ \[Process\ exited\ with\ code\ (-?[0-9]+)\] ]]; then exit_code=${BASH_REMATCH[1]}
      else exit_code=0; fi
      duration=
      ;;
    cursor)
      event=$(field .hook_event_name)
      conversation=$(field .conversation_id)
      command=$(field .tool_input.command)
      cwd=$(field '.tool_input.working_directory // .cwd')
      key="$conversation:$(field .tool_use_id)"
      case $event in
        preToolUse) phase=pre ;;
        postToolUse)
          phase=post
          exit_code=$(jq -r '(.tool_output | (try fromjson catch {}) | .exitCode) // 0' <<<"$payload")
          ;;
        postToolUseFailure)
          phase=post
          if [[ $(field .failure_type) == timeout ]]; then exit_code=124; else exit_code=1; fi
          ;;
        *) phase=other ;;
      esac
      duration_ms=$(field .duration)
      duration=${duration_ms:+$((duration_ms * 1000000))}
      ;;
    crush)
      event=$(field .hook_event_name)
      conversation=$(field .session_id)
      command=$(field .tool_input.command)
      cwd=$(field .cwd)
      key="$conversation:$(field .tool_use_id)"
      response=$(jq -r '.tool_response | if type == "string" then . else tojson end' <<<"$payload")
      case $event in
        PreToolUse) phase=pre ;;
        PostToolUse)
          phase=post
          if [[ $response =~ Exit\ code\ (-?[0-9]+)[[:space:]]*$ ]]; then exit_code=${BASH_REMATCH[1]}
          elif [[ $response == *"Command was aborted before completion"* ]]; then exit_code=130
          else exit_code=0; fi
          ;;
        PostToolUseFailure) phase=post exit_code=1 ;;
        *) phase=other ;;
      esac
      duration=
      ;;
    *)
      echo "atuin-port-hook: unknown harness '$harness'" >&2
      return 0
      ;;
  esac
}

record() {
  local dir=$state_root/$harness
  local state id
  state=$dir/$(digest "$key")
  export ATUIN_SESSION
  ATUIN_SESSION=$(digest "$harness:$conversation")
  case $phase in
    pre)
      [[ -n $command ]] || return 0
      mkdir -p "$dir"
      id=$(cd "${cwd:-$HOME}" 2>/dev/null && atuin history start --author "$harness" --author-kind agent -- "$command") || return 0
      printf '%s\n%s\n' "$id" "$conversation" >"$state"
      ;;
    post)
      [[ -f $state ]] || return 0
      read -r id <"$state"
      rm -f "$state"
      atuin history end --exit "${exit_code:-0}" ${duration:+--duration "$duration"} "$id" >/dev/null || true
      ;;
    end)
      [[ -d $dir ]] || return 0
      local open open_id open_conversation
      for open in "$dir"/*; do
        [[ -f $open ]] || continue
        { read -r open_id; read -r open_conversation; } <"$open"
        [[ $open_conversation == "$conversation" ]] || continue
        atuin history end --exit 1 "$open_id" >/dev/null || true
        rm -f "$open"
      done
      ;;
  esac
}

parse || true
reply "${phase:-other}"
record >/dev/null 2>&1 || true
exit 0
