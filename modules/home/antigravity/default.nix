{ config, lib, pkgs, ... }:

let
  homeDir = config.home.homeDirectory;
  agyGuard = "${pkgs.martin.claude-hooks}/bin/agy-guard";
  eager = tools: lib.genAttrs tools (_: { eager = true; });
  hasVesalius = lib.meta.availableOn pkgs.stdenv.hostPlatform pkgs.martin.vesalius-bin;
  mcpSeed = {
    fff = {
      command = "${pkgs.martin.claude-hooks}/bin/fff-mcp-agy";
      args = [ "${pkgs.martin.fff-mcp}/bin/fff-mcp" "--no-update-check" ];
      tools = eager [ "find_files" "grep" "multi_grep" ];
    };
    codedb = {
      command = "${homeDir}/bin/codedb";
      args = [ "mcp" ];
      tools = eager [ "codedb_context" "codedb_explain" "codedb_callpath" ];
    };
    code = {
      command = "${pkgs.martin.swarm-run}/bin/swarm-run";
      args = [ "mcp" ];
      tools = eager [ "code_query" "code_edit" "code_check" ];
    };
  } // lib.optionalAttrs hasVesalius {
    vesalius = {
      command = "${pkgs.martin.swarm-run}/bin/swarm-run";
      args = [ "vesalius-mcp" "--bin" "${pkgs.martin.vesalius-bin}/bin/vesalius" ];
      tools = eager [ "usages" ];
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
        next=$("$jqBin" --argjson s "$seed" '.mcpServers = ((((.mcpServers // {}) | del(.drafts, ."plannotator-inbox", .stitch)) | with_entries(select(.value.command != null))) + $s)' <<<"$current")
        if [ "$("$jqBin" -c '.' <<<"$next")" != "$current" ]; then
          tmp=$(mktemp "$target.XXXXXX")
          printf '%s\n' "$next" > "$tmp" && mv "$tmp" "$target"
          echo "antigravity-mcp: updated $target" >&2
        fi
      fi
    done
  '';

  home.activation.vesaliusPruneBroadIndexes = lib.mkIf hasVesalius (lib.hm.dag.entryAfter [ "writeBoundary" ] ''
    for meta in "${homeDir}/Library/Application Support/Vesalius/Indexes"/*/repository.json; do
      [ -f "$meta" ] || continue
      root=$("${pkgs.jq}/bin/jq" -r '.path // "unknown"' "$meta") || continue
      prefix=''${root%/}
      case "${homeDir}/" in
        "$prefix"/*)
          if [ -n "''${DRY_RUN:-}" ]; then
            echo "vesalius-prune-indexes: would remove the index of $root" >&2
          else
            rm -rf -- "''${meta%/repository.json}"
            echo "vesalius-prune-indexes: removed the index of $root" >&2
          fi
          ;;
      esac
    done
  '');

  home.activation.antigravityPruneDuplicatePlugins = lib.hm.dag.entryAfter [ "writeBoundary" ] ''
    agentSkills="${homeDir}/.gemini/config/plugins/agent-skills"
    if [ -e "$agentSkills" ] || [ -L "$agentSkills" ]; then
      if [ -n "''${DRY_RUN:-}" ]; then
        echo "antigravity-prune-plugins: would remove $agentSkills" >&2
      else
        rm -rf -- "$agentSkills"
        echo "antigravity-prune-plugins: removed $agentSkills" >&2
      fi
    fi

    cfArtifacts="${homeDir}/.gemini/config/plugins/cloudflare/skills/artifacts"
    cfDisabled="${homeDir}/.gemini/config/plugins/cloudflare/skills-disabled"
    if [ -e "$cfArtifacts" ] || [ -L "$cfArtifacts" ]; then
      if [ -n "''${DRY_RUN:-}" ]; then
        echo "antigravity-prune-plugins: would move $cfArtifacts to $cfDisabled/artifacts" >&2
      else
        mkdir -p "$cfDisabled"
        rm -rf -- "$cfDisabled/artifacts"
        mv -- "$cfArtifacts" "$cfDisabled/artifacts"
        echo "antigravity-prune-plugins: moved $cfArtifacts to $cfDisabled/artifacts" >&2
      fi
    fi
  '';

  home.activation.antigravityWorkflows = lib.hm.dag.entryAfter [ "linkGeneration" ] ''
    wfDir="${homeDir}/.gemini/config/workflows"
    if [ -d "$wfDir" ]; then
      if [ -n "''${DRY_RUN:-}" ]; then
        echo "antigravity-workflows: would remove legacy workflow symlinks in $wfDir" >&2
      else
        ${pkgs.findutils}/bin/find "$wfDir" -type l -delete 2>/dev/null || true
        ${pkgs.findutils}/bin/find "$wfDir" -xtype l -delete 2>/dev/null || true
        rmdir "$wfDir" 2>/dev/null || true
      fi
    fi
  '';
}
