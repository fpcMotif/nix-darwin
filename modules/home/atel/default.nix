{ config, lib, pkgs, ... }:

let
  enabled = config.martin.development.atel;
  atelExe = lib.getExe pkgs.martin.atel;
  piAuto = pkgs.runCommand "atel-pi-auto.ts" { } ''
    export PI_CODING_AGENT_DIR="$TMPDIR/pi-agent"
    ${atelExe} attach --global pi >/dev/null
    install -Dm0644 "$PI_CODING_AGENT_DIR/extensions/atel-auto.ts" "$out"
  '';
  ompAuto = pkgs.replaceVars ./omp-auto.ts {
    atel = atelExe;
  };
  codexHook = pkgs.writeShellApplication {
    name = "atel-codex-hook";
    runtimeInputs = [ pkgs.coreutils pkgs.gnugrep ];
    text = ''
      if [ -n "''${ATEL_CAPTURE_STATUS_DIR:-}" ]; then
        exit 0
      fi
      dir=$PWD
      project=""
      while :; do
        if [ ! -L "$dir/.atel" ] && [ -d "$dir/.atel" ] && [ ! -L "$dir/.atel/events.sqlite" ] && [ -f "$dir/.atel/events.sqlite" ]; then
          project=$dir
          break
        fi
        parent=$(dirname "$dir")
        [ "$parent" = "$dir" ] && break
        dir=$parent
      done
      [ -n "$project" ] || exit 0
      if [ -f "$project/.codex/hooks.json" ] && grep -qF ': atel-adapter=1;' "$project/.codex/hooks.json"; then
        exit 0
      fi
      ${atelExe} --project "$project" hook codex >/dev/null || true
    '';
  };
  codexHookExe = lib.getExe codexHook;
  codexEvents = [
    "SessionStart"
    "SessionEnd"
    "UserPromptSubmit"
    "PreToolUse"
    "PermissionRequest"
    "PostToolUse"
    "SubagentStart"
    "SubagentStop"
    "Stop"
    "Interrupt"
    "PreCompact"
    "PostCompact"
    "PreModelRequest"
    "PostModelRequest"
  ];
  codexHooks = lib.concatMapStrings
    (event:
      let
        timeout = if event == "SessionEnd" || event == "Interrupt" then 3 else 10;
      in
      ''
        [[hooks.${event}]]
        [[hooks.${event}.hooks]]
        type = "command"
        command = "${codexHookExe}"
        timeout = ${toString timeout}

      '')
    codexEvents;
in
{
  options.martin.development.atel = lib.mkOption {
    type = lib.types.bool;
    default = true;
    example = false;
    description = ''
      Install atel and wire global auto-discovery adapters for Pi, OMP, and
      Codex. Each adapter stays dormant until a project directory holds
      .atel/events.sqlite (created via atel init or atel init --storage-only).
    '';
  };

  config = lib.mkIf enabled {
    home.packages = [ pkgs.martin.atel ];
    home.file.".pi/agent/extensions/atel-auto.ts".source = piAuto;
    home.file.".omp/agent/extensions/atel-auto.ts".source = ompAuto;
    martin.agentSurface.codexRequirements = codexHooks;
  };
}
