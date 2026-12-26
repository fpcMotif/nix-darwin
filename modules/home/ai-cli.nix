{ config, lib, pkgs, ... }:

{
  programs.zsh.initContent = lib.mkAfter (''
    _unset_ai_env() {
      unset ANTHROPIC_API_KEY ANTHROPIC_API_URL ANTHROPIC_BASE_URL ANTHROPIC_AUTH_TOKEN \
            OPENAI_API_KEY OPENAI_API_KEY_ID OPENAI_BASE_URL OPENAI_API_BASE OPENAI_ENDPOINT \
            CODEX_API_KEY CODEX_BASE_URL \
            AMP_API_KEY AMP_URL AMP_API_BASE_URL
    }

    _claude_project_setting() {
      local key="$1"
      local dir="$PWD"
      local f val
      while [[ "$dir" != "/" && "$dir" != "$HOME" ]]; do
        for f in "$dir/.claude/settings.local.json" "$dir/.claude/settings.json"; do
          if [[ -f "$f" ]] && (( $+commands[jq] )); then
            val=$(jq -r --arg k "$key" 'if (.[$k] | type) == "boolean" then (.[$k] | tostring) else empty end' "$f" 2>/dev/null)
            if [[ -n "$val" ]]; then
              printf '%s\n' "$val"
              return 0
            fi
          fi
        done
        dir="''${dir:h}"
      done
      return 1
    }

    _claude_feature_env() {
      if [[ -z "''${CLAUDE_CODE_DISABLE_ARTIFACT+x}" ]]; then
        if [[ "$(_claude_project_setting enableArtifact)" != "true" ]]; then
          export CLAUDE_CODE_DISABLE_ARTIFACT=1
        fi
      fi
      if [[ -z "''${CLAUDE_CODE_DISABLE_WORKFLOWS+x}" ]]; then
        if [[ "$(_claude_project_setting enableWorkflows)" != "true" ]]; then
          export CLAUDE_CODE_DISABLE_WORKFLOWS=1
        fi
      fi
      if [[ -z "''${CLAUDE_CODE_DISABLE_BUNDLED_SKILLS+x}" ]]; then
        if [[ "$(_claude_project_setting disableBundledSkills)" != "false" ]]; then
          export CLAUDE_CODE_DISABLE_BUNDLED_SKILLS=1
        fi
      fi
    }

    # `claude`/`cc` start without standing ultracode, which tells the model to
    # run a dynamic workflow on every substantive task. A prompt that contains
    # the keyword "ultracode" opts that one turn into a workflow instead.
    cofficial() {
      (
        _unset_ai_env
        _claude_feature_env
        "$HOME/.local/bin/claude" --dangerously-skip-permissions "$@"
      )
    }

    claude() {
      (
        _unset_ai_env
        _claude_feature_env
        command "$HOME/.local/bin/claude" "$@"
      )
    }

    cc() { cofficial "$@" }
    claude-artifact() { CLAUDE_CODE_DISABLE_ARTIFACT=0 claude "$@" }
    cc-artifact() { CLAUDE_CODE_DISABLE_ARTIFACT=0 cofficial "$@" }

    _claude_json_toggle() {
      local cmd="$1" label="$2" cfg="$3" action="$4" on_jq="$5" off_jq="$6" status_jq="$7"
      if [[ ! -f "$cfg" ]]; then
        printf '%s: missing %s\n' "$cmd" "$cfg" >&2
        return 1
      fi
      case "$action" in
        on|true)
          local tmp
          tmp=$(mktemp "''${cfg}.tmp.XXXXXX") || return 1
          if jq "$on_jq" "$cfg" > "$tmp" && chmod 600 "$tmp"; then
            mv -- "$tmp" "$cfg" && printf '%s: enabled (open a new Claude session)\n' "$label"
          else
            rm -f -- "$tmp"
            return 1
          fi
          ;;
        off|false)
          local tmp
          tmp=$(mktemp "''${cfg}.tmp.XXXXXX") || return 1
          if jq "$off_jq" "$cfg" > "$tmp" && chmod 600 "$tmp"; then
            mv -- "$tmp" "$cfg" && printf '%s: disabled (open a new Claude session)\n' "$label"
          else
            rm -f -- "$tmp"
            return 1
          fi
          ;;
        status)
          jq -r --arg label "$label" "$status_jq" "$cfg"
          ;;
        *)
          printf 'usage: %s [on|off|status]\n' "$cmd" >&2
          return 2
          ;;
      esac
    }

  '' + lib.optionalString pkgs.stdenv.hostPlatform.isDarwin ''
    claude-browser() {
      _claude_json_toggle \
        claude-browser \
        Claude_Browser \
        "$HOME/Library/Application Support/Claude/claude_desktop_config.json" \
        "''${1:-status}" \
        '.preferences.coworkBrowserToolsEnabled = true' \
        '.preferences.coworkBrowserToolsEnabled = false' \
        '$label + ": " + (if .preferences.coworkBrowserToolsEnabled then "enabled" else "disabled" end)'
    }

    claude-computer-use() {
      _claude_json_toggle \
        claude-computer-use \
        computer-use \
        "$HOME/Library/Application Support/Claude/claude_desktop_config.json" \
        "''${1:-status}" \
        '.preferences.chicagoChoiceByOrgAccount |= with_entries(.value.enabled = true)' \
        '.preferences.chicagoChoiceByOrgAccount |= with_entries(.value.enabled = false)' \
        '$label + ": " + (if ([.preferences.chicagoChoiceByOrgAccount[]?.enabled] | any) then "enabled" else "disabled" end)'
    }
  '' + ''

    claude-artifacts() {
      _claude_json_toggle \
        claude-artifacts \
        claude-artifacts \
        "$HOME/.claude/settings.json" \
        "''${1:-status}" \
        '.env.CLAUDE_CODE_DISABLE_ARTIFACT = "0"' \
        '.env.CLAUDE_CODE_DISABLE_ARTIFACT = "1"' \
        '$label + ": " + (if .env.CLAUDE_CODE_DISABLE_ARTIFACT == "1" then "disabled" else "enabled" end)'
    }

    _codex_cli() {
      if (( $+commands[codex-safe] )); then
        command codex-safe "$@"
      else
        command codex "$@"
      fi
    }
    codex() { _codex_cli "$@" }
  '' + lib.optionalString config.martin.piOmp.enable ''

    pi() {
      (_unset_ai_env; command pi "$@")
    }
  '');
}
