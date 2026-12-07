{ config, lib, pkgs, ... }:

let
  inherit (pkgs.stdenv.hostPlatform) isDarwin;
  homeDir = config.home.homeDirectory;
  agyGuard = "${pkgs.martin.claude-hooks}/bin/agy-guard";
  eager = tools: lib.genAttrs tools (_: { eager = true; });
  mcpSeed = {
    fff = {
      command = "/etc/profiles/per-user/${config.home.username}/bin/fff-mcp";
      args = [ "--no-update-check" ];
      tools = eager [ "grep" "multi_grep" "find_files" ];
    };
    codedb = {
      command = "${homeDir}/bin/codedb";
      args = [ "mcp" ];
      tools = eager [ "codedb_context" "codedb_explain" "codedb_callpath" "codedb_list_dir" ];
    };
  } // lib.optionalAttrs isDarwin {
    vesalius = {
      command = "/etc/profiles/per-user/${config.home.username}/bin/vesalius";
      args = [ "mcp" ];
      tools = eager [ "feature_map" "usages" "outline" "architecture" "dependency_cycles" ];
    };
    drafts = {
      command = "/etc/profiles/per-user/${config.home.username}/bin/drafts-mcp-server";
      args = [ ];
    };
    plannotator-inbox = {
      command = "/etc/profiles/per-user/${config.home.username}/bin/plannotator";
      args = [ "inbox" "mcp" ];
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
            matcher = "run_command";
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
          current=$("$jqBin" -c '.' "$target" 2>/dev/null || echo "{}")
        fi
        next=$("$jqBin" --argjson s "$seed" '.mcpServers = ((.mcpServers // {}) + $s)' <<<"$current")
        if [ "$("$jqBin" -c '.' <<<"$next")" != "$current" ]; then
          tmp=$(mktemp)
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
      ${pkgs.findutils}/bin/find "$wfDir" -type l ! -exec test -e {} \; -delete 2>/dev/null || true
      for s in "$skillDir"/*; do
        if [ -f "$s/SKILL.md" ]; then
          name=$(basename "$s")
          ln -sf "$s/SKILL.md" "$wfDir/$name.md"
        fi
      done
    fi
  '';
}
