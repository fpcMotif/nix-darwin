{ config, lib, pkgs, ... }:

let
  atuinExe = "${config.home.profileDirectory}/bin/atuin";
  hookEvents = [ "PreToolUse" "PostToolUse" "PostToolUseFailure" ];
  claudeHooks = map
    (event: {
      inherit event;
      matcher = "Bash";
      command = "${atuinExe} hook claude-code";
      async = event != "PreToolUse";
    })
    hookEvents;
  codexHooks = lib.concatMapStrings
    (event: ''
      [[hooks.${event}]]
      matcher = "^Bash$"
      [[hooks.${event}.hooks]]
      type = "command"
      command = "${atuinExe} hook codex"

    '')
    hookEvents;
  pluginAgents = [ "amp" "opencode" "pi" "omp" "grok" ];
  pluginFiles = [
    ".config/amp/plugins/atuin.ts"
    ".config/opencode/plugins/atuin.ts"
    ".pi/agent/extensions/atuin.ts"
    ".omp/agent/extensions/atuin.ts"
    ".grok/hooks/atuin.json"
  ];
  agentPlugins = pkgs.runCommand "atuin-agent-plugins-${config.programs.atuin.package.version}" { } ''
    export HOME=$TMPDIR/home XDG_CONFIG_HOME=$TMPDIR/home/.config ATUIN_HOME=$TMPDIR/atuin
    mkdir -p $HOME/.config/amp $HOME/.config/opencode $HOME/.pi/agent $HOME/.omp/agent $HOME/.grok
    ${lib.getExe config.programs.atuin.package} setup --only --agent-history --no-import \
      --agents ${lib.concatStringsSep "," pluginAgents}
    for f in ${lib.escapeShellArgs pluginFiles}; do
      install -Dm0644 "$HOME/$f" "$out/$f"
      substituteInPlace "$out/$f" --replace-fail "${lib.getExe config.programs.atuin.package}" "${atuinExe}"
    done
  '';
  portHook = harness: "${lib.getExe pkgs.martin.atuin-port-hook} ${harness}";
  portCommand = harness: { type = "command"; command = portHook harness; timeout = 10; };
  claudeShapedHooks = matcher: harness: events:
    lib.genAttrs events (_: [{ inherit matcher; hooks = [ (portCommand harness) ]; }]);
in
{
  programs.atuin = {
    enable = true;
    package = pkgs.martin.atuin-bin;
    enableZshIntegration = true;
    flags = [ "--disable-up-arrow" ];
    daemon.enable = true;
    settings = {
      auto_sync = false;
      update_check = false;
      search_mode = "fuzzy";
      workspaces = true;
      style = "compact";
      inline_height = 20;
      keymap_mode = "auto";
      enter_accept = false;
      search.filters = [ "workspace" "directory" "session" "host" "global" ];
      daemon.socket_path = "${config.home.homeDirectory}/.atuin/data/daemon.sock";
      threads = {
        enabled = true;
        capture_tools = true;
      };
    };
  };

  home.file = lib.genAttrs pluginFiles (f: { source = "${agentPlugins}/${f}"; }) // {
    ".atuin/config.toml".source = config.xdg.configFile."atuin/config.toml".source;
    ".factory/hooks.json".text = builtins.toJSON
      (claudeShapedHooks "Execute" "droid" [ "PreToolUse" "PostToolUse" ] // {
        SessionEnd = [{ hooks = [ (portCommand "droid") ]; }];
      });
    ".cursor/hooks.json".text = builtins.toJSON {
      version = 1;
      hooks = lib.genAttrs [ "preToolUse" "postToolUse" "postToolUseFailure" ]
        (_: [{ command = portHook "cursor"; matcher = "Shell"; }]);
    };
  };

  martin.agentSurface.antigravityHookGroups.atuin =
    claudeShapedHooks "run_command" "agy" [ "PreToolUse" "PostToolUse" ];

  martin.agentSurface.crushHooks = lib.genAttrs hookEvents
    (_: [{ matcher = "^bash$"; command = portHook "crush"; timeout = 10; }]);

  programs.fzf.historyWidget.command = "";

  programs.zsh.initContent = lib.mkAfter ''
    bindkey -M vicmd '^r' atuin-search-vicmd
  '';

  martin.agentSurface.claudeHooks.add = claudeHooks;
  martin.agentSurface.codexRequirements = codexHooks;
}
