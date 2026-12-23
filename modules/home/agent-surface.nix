{ config, lib, pkgs, ... }:

let
  cfg = config.martin.agentSurface;
  hookSpec = lib.types.attrsOf (lib.types.nullOr (lib.types.either lib.types.str lib.types.bool));
in
{
  options.martin.agentSurface = {
    skillTargetDirs = lib.mkOption {
      type = lib.types.attrsOf lib.types.str;
      readOnly = true;
      internal = true;
      description = "Home-relative skill picker dirs, shared by agent-skills targets and every sweep.";
      default = {
        agents = ".agents/skills";
        claude = ".claude/skills";
        cursor = ".cursor/skills";
        codex = ".codex/skills";
        xdg-agents = ".config/agents/skills";
        crush = ".config/crush/skills";
        factory = ".factory/skills";
        opencode = ".config/opencode/skills";
        pi = ".pi/agent/skills";
        # Antigravity CLI (`agy`) and Desktop scan this dir globally.
        gemini = ".gemini/config/skills";
      };
    };

    guideSections = {
      startup = lib.mkOption {
        type = lib.types.listOf lib.types.path;
        default = [ ];
        internal = true;
        description = "Sections appended to every host's startup guide.";
      };
      tooling = lib.mkOption {
        type = lib.types.listOf lib.types.path;
        default = [ ];
        internal = true;
        description = "Sections appended to every host's tooling guide.";
      };
    };

    guideCatalog = lib.mkOption {
      type = lib.types.raw;
      readOnly = true;
      internal = true;
      description = "The rendered Agent guides for every host, evaluated once.";
    };

    claudeHooks = {
      add = lib.mkOption {
        type = lib.types.listOf hookSpec;
        default = [ ];
        internal = true;
        description = "Claude Code hooks the settings reconciler adds.";
      };
      remove = lib.mkOption {
        type = lib.types.listOf hookSpec;
        default = [ ];
        internal = true;
        description = "Claude Code hooks the settings reconciler removes.";
      };
    };

    crushHooks = lib.mkOption {
      type = lib.types.attrsOf (lib.types.listOf (lib.types.attrsOf lib.types.anything));
      default = { };
      internal = true;
      description = "Crush hooks by event, written to the hooks key of crush.json.";
    };

    antigravityHookGroups = lib.mkOption {
      type = lib.types.attrsOf lib.types.anything;
      default = { };
      internal = true;
      description = "Named hook groups merged into ~/.gemini/config/hooks.json.";
    };

    codexRequirements = lib.mkOption {
      type = lib.types.lines;
      default = "";
      internal = true;
      description = "TOML for /etc/codex/requirements.toml; empty writes no file.";
    };

    codeSearchMcpServers = lib.mkOption {
      type = lib.types.attrsOf lib.types.anything;
      readOnly = true;
      internal = true;
      description = "Shared code-search MCP server definitions (fff, codedb, vesalius) consumed by Pi and Antigravity.";
    };
  };

  config.martin.agentSurface = {
    guideCatalog = import ./agent-instructions/guides.nix {
      inherit lib pkgs;
      startupSections = cfg.guideSections.startup;
      toolingSections = cfg.guideSections.tooling;
    };

    codeSearchMcpServers =
      let
        homeDir = config.home.homeDirectory or "";
        hasVesalius = lib.meta.availableOn pkgs.stdenv.hostPlatform pkgs.martin.vesalius-bin;
      in
      {
        fff = {
          command = "${pkgs.martin.swarm-run}/bin/swarm-run";
          args = [ "fff-mcp" "--bin" "${pkgs.martin.fff-mcp}/bin/fff-mcp" ];
          description = "Fuzzy file finder (find_files) and fast per-repo indexed code search (grep, multi_grep).";
        };
        codedb = {
          command = "${homeDir}/bin/codedb";
          args = [ "mcp" ];
          env = {
            CODEDB_NO_AUTO_UPDATE = "1";
            CODEDB_INSTALL_DEEPWIKI = "0";
          };
          description = "Indexed repo outlines, symbol definitions (codedb_explain), call paths (codedb_callpath), and task context (codedb_context).";
        };
      } // lib.optionalAttrs hasVesalius {
        vesalius = {
          command = "${pkgs.martin.swarm-run}/bin/swarm-run";
          args = [ "vesalius-mcp" "--bin" "${pkgs.martin.vesalius-bin}/bin/vesalius" ];
          description = "TypeScript and Swift semantic usages, impact, outlines, and feature maps.";
        };
      };
  };
}
