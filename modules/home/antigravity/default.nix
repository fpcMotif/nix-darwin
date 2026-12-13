{ config, lib, pkgs, ... }:

let
  homeDir = config.home.homeDirectory;
  agyGuard = "${pkgs.martin.claude-hooks}/bin/agy-guard";
  eager = tools: lib.genAttrs tools (_: { eager = true; });
  mcpSeed = {
    fff = {
      command = "${pkgs.martin.fff-mcp}/bin/fff-mcp";
      args = [ "--no-update-check" ];
      tools = eager [ "find_files" "grep" "multi_grep" ];
    };
    vesalius = {
      command = "${pkgs.martin.vesalius-bin}/bin/vesalius";
      args = [ "mcp" ];
      tools = eager [ "usages" ];
    };
    codedb = {
      command = "${homeDir}/bin/codedb";
      args = [ "mcp" ];
      tools = eager [ "codedb_context" "codedb_explain" "codedb_callpath" ];
    };
  };
  mcpSeedJson = builtins.toJSON mcpSeed;
in
{
  home.file = {
    ".gemini/config/hooks/agy-guard".source = agyGuard;
    ".gemini/config/plugins/autoresearch".source = pkgs.martin.autoresearch-plugin;
    ".gemini/config/hooks.json".source = pkgs.writeText "antigravity-hooks.json" (builtins.toJSON (config.martin.agentSurface.antigravityHookGroups // {
      shell-guards = {
        SessionStart = [
          {
            type = "command";
            command = "~/.gemini/config/hooks/agy-guard";
            timeout = 5;
          }
        ];
        PreToolUse = [
          {
            matcher = "^(run_command|read_file|view_file)$";
            hooks = [
              {
                type = "command";
                command = "~/.gemini/config/hooks/agy-guard";
                timeout = 10;
              }
            ];
          }
        ];
      };
    }));
  };

  home.activation.antigravityMcp = lib.hm.dag.entryAfter [ "writeBoundary" ] ''
    jqBin="${pkgs.jq}/bin/jq"
    seed=${lib.escapeShellArg mcpSeedJson}
    for target in "${homeDir}/.gemini/config/mcp_config.json" "${homeDir}/.gemini/antigravity/mcp_config.json"; do
      if [ -n "''${DRY_RUN:-}" ]; then
        echo "antigravity-mcp: would reconcile $target" >&2
      else
        mkdir -p "$(dirname "$target")"
        current="{}"
        if [ -f "$target" ]; then
          current=$("$jqBin" -ce 'select(type == "object")' "$target") || {
            echo "antigravity-mcp: invalid JSON object in $target" >&2
            continue
          }
        fi
        next=$("$jqBin" --argjson s "$seed" '.mcpServers = (((.mcpServers // {}) | del(.drafts, ."plannotator-inbox")) + $s)' <<<"$current")
        if [ "$("$jqBin" -c '.' <<<"$next")" != "$current" ]; then
          tmp=$(mktemp "$target.XXXXXX")
          printf '%s\n' "$next" > "$tmp" && mv "$tmp" "$target"
          echo "antigravity-mcp: updated $target" >&2
        fi
      fi
    done
  '';

  home.activation.antigravityWorkflows = lib.hm.dag.entryAfter [ "linkGeneration" ] ''
    wfDir="${homeDir}/.gemini/config/workflows"
    skillDir="${homeDir}/.gemini/config/skills"
    if [ -n "''${DRY_RUN:-}" ]; then
      echo "antigravity-workflows: would mirror skills from $skillDir to $wfDir" >&2
    elif [ -d "$skillDir" ]; then
      mkdir -p "$wfDir"
      ${pkgs.findutils}/bin/find "$wfDir" -xtype l -delete 2>/dev/null || true
      staleWorkflowLinks=()
      for s in "$skillDir"/*; do
        if [ -f "$s/SKILL.md" ]; then
          name="''${s##*/}"
          if [ ! "$wfDir/$name.md" -ef "$s/SKILL.md" ] || [ ! -L "$wfDir/$name.md" ]; then
            staleWorkflowLinks+=("$s/SKILL.md" "$wfDir/$name.md")
          fi
        fi
      done
      if [ "''${#staleWorkflowLinks[@]}" -gt 0 ]; then
        printf '%s\0' "''${staleWorkflowLinks[@]}" | ${pkgs.findutils}/bin/xargs -0 -n 2 ln -sf
      fi
    fi
  '';
}
