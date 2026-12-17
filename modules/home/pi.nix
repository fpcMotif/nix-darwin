{ config, lib, pkgs, currentSystemUserHome, ... }:

let
  piShellGuard = pkgs.replaceVars ./pi-shell-guard.ts {
    agyGuard = "${pkgs.martin.claude-hooks}/bin/agy-guard";
    batchHint = "[codemode] Multiple serial direct calls in one turn: batch remaining independent reads, searches (fff/codedb/vesalius), or bash checks in one codemode Promise.allSettled script.";
  };
  ompShellGuard = pkgs.replaceVars ./pi-shell-guard.ts {
    agyGuard = "${pkgs.martin.claude-hooks}/bin/agy-guard";
    batchHint = "[eval] Multiple serial direct calls in one turn: batch remaining independent reads, Python/JS analysis, or fff/codedb/vesalius queries in one eval cell.";
  };
  updater = pkgs.writeShellApplication {
    name = "pi-update-extensions";
    runtimeInputs = [
      pkgs.martin.pi-coding-agent
      pkgs.martin.bun-canary-bin
      pkgs.git
      pkgs.cacert
    ];
    text = ''
      export HOME=${lib.escapeShellArg currentSystemUserHome}
      export PATH="$PATH:/usr/bin:/bin:/usr/sbin:/sbin"
      export SSL_CERT_FILE=${pkgs.cacert}/etc/ssl/certs/ca-bundle.crt

      echo "=== $(date '+%Y-%m-%d %H:%M:%S') pi extension update ==="
      pi update --extensions --no-approve
    '';
  };
in
{
  options.martin.piOmp.enable = lib.mkEnableOption "the pi and omp agents, their shell wrappers, and the daily pi extension update";

  config = lib.mkMerge [
    (lib.mkIf pkgs.stdenv.hostPlatform.isDarwin {
      home.file = {
        ".pi/agent/mcp.json".text = builtins.toJSON {
          "$schema" = "https://pi.dev/schemas/mcp.schema.json";
          mcpServers = config.martin.agentSurface.codeSearchMcpServers;
        };
        ".pi/agent/extensions/shell-guard.ts".source = piShellGuard;
        ".omp/agent/mcp.json".text = builtins.toJSON {
          mcpServers = config.martin.agentSurface.codeSearchMcpServers;
        };
        ".omp/agent/extensions/shell-guard.ts".source = ompShellGuard;
        ".omp/agent/themes/rose-pine-moon.json" = {
          source = ./omp-themes/rose-pine-moon.json;
          force = true;
        };
      };
    })
    (lib.mkIf (config.martin.piOmp.enable && pkgs.stdenv.hostPlatform.isDarwin) {
      home.packages = [ pkgs.martin.pi-coding-agent pkgs.martin.oh-my-pi ];
      launchd.agents.pi-extension-update = {
        enable = true;
        config = {
          ProgramArguments = [ (lib.getExe updater) ];
          StartCalendarInterval = {
            Hour = 6;
            Minute = 15;
          };
          RunAtLoad = false;
          ProcessType = "Background";
          LowPriorityIO = true;
          StandardOutPath = "${currentSystemUserHome}/Library/Logs/pi-extension-update.log";
          StandardErrorPath = "${currentSystemUserHome}/Library/Logs/pi-extension-update.log";
        };
      };
    })
  ];
}
