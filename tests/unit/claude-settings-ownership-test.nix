{ pkgs, lib, ... }:

let
  seedSettings = {
    model = "opus";
    env = { API_TIMEOUT_MS = "3000000"; };
    permissions = {
      allow = [ "Bash(nix *)" ];
      deny = [ "Read(~/.ssh/**)" ];
      ask = [ "Read(~/Downloads/**)" ];
      defaultMode = "bypassPermissions";
    };
    enabledPlugins = {
      "parked@official" = true;
      "kept@official" = true;
    };
    hooks.PreToolUse = [
      {
        matcher = "Read";
        hooks = [{ type = "command"; command = "$HOME/.claude/hooks/read-guard.sh"; }];
      }
    ];
    autoMemoryEnabled = false;
    autoDreamEnabled = false;
    worktree = { symlinkDirectories = [ "node_modules" ".cache" ]; };
  };
  seed = pkgs.writeText "claude-settings-ownership-seed.json" (builtins.toJSON seedSettings);
  basePolicy = {
    own = [
      { path = [ "permissions" "allow" ]; value = [ "Bash(nix *)" ]; }
      { path = [ "permissions" "deny" ]; value = [ "Read(~/.ssh/**)" ]; }
      { path = [ "permissions" "ask" ]; value = [ "Read(~/Downloads/**)" ]; }
      { path = [ "permissions" "defaultMode" ]; value = "bypassPermissions"; }
      { path = [ "skillOverrides" "duplicate-skill" ]; value = "off"; }
      { path = [ "enabledPlugins" "parked@official" ]; value = false; }
      { path = [ "autoMemoryEnabled" ]; value = false; }
      { path = [ "autoDreamEnabled" ]; value = false; }
      { path = [ "worktree" "symlinkDirectories" ]; value = [ "node_modules" ".cache" ]; }
      { path = [ "statusLine" "type" ]; value = "command"; }
      { path = [ "statusLine" "command" ]; value = "$HOME/.claude/statusline"; }
    ];
    default = [
      { path = [ "env" "API_TIMEOUT_MS" ]; value = "3000000"; }
      { path = [ "env" "MISSING_DEFAULT" ]; value = "filled-by-nix"; }
      { path = [ "env" "NULL_DEFAULT" ]; value = "not-null"; }
      { path = [ "env" "FALSE_DEFAULT" ]; value = "not-false"; }
    ];
    retire = [
      { path = [ "env" "BASH_DEFAULT_TIMEOUT_MS" ]; value = "10000"; }
      { path = [ "env" "BASH_MAX_TIMEOUT_MS" ]; value = "600000"; }
    ];
    add = [
      {
        event = "PreToolUse";
        matcher = "Bash";
        command = "$HOME/.claude/hooks/shell-guard.sh";
      }
      {
        event = "PostToolUse";
        matcher = "Edit";
        command = "$HOME/.claude/hooks/edit-batch-nudge.sh";
      }
    ];
  };
  oldPolicy = basePolicy // {
    own = basePolicy.own ++ [
      { path = [ "skillOverrides" "retired-unchanged" ]; value = "off"; }
      { path = [ "skillOverrides" "retired-edited" ]; value = "off"; }
    ];
  };
  retiredSeedPolicy = basePolicy // {
    own = builtins.filter (entry: entry.path != [ "autoMemoryEnabled" ]) basePolicy.own;
  };
  hooksOldPolicy = basePolicy // {
    add = basePolicy.add ++ [
      { event = "PreToolUse"; matcher = "Read"; command = "$HOME/.claude/hooks/retired.sh"; }
      { event = "PostToolUse"; matcher = "Edit"; command = "$HOME/.claude/hooks/moved.sh"; }
    ];
  };
  hooksNewPolicy = basePolicy // {
    add = basePolicy.add ++ [
      { event = "PostToolUse"; matcher = "Edit|Write"; command = "$HOME/.claude/hooks/moved.sh"; }
      { event = "PostToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/record.sh"; }
    ];
  };
  hooksAsyncPolicy = basePolicy // {
    add = basePolicy.add ++ [
      { event = "PostToolUse"; matcher = "Edit|Write"; command = "$HOME/.claude/hooks/moved.sh"; }
      { event = "PostToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/record.sh"; async = true; }
    ];
  };
  directHook = import ../../modules/home/claude/direct-hook.nix { inherit lib; };
  hooksDirectPolicy = basePolicy // {
    add = basePolicy.add ++ map directHook [
      { event = "PostToolUse"; matcher = "Edit|Write"; command = "$HOME/.claude/hooks/moved.sh"; }
      { event = "PostToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/record.sh --flag"; async = true; }
      { event = "PostToolUse"; matcher = "Bash"; command = "/opt/bin/history hook claude-code"; async = true; }
      { event = "PreToolUse"; matcher = "Read"; command = "$HOME/.claude/hooks/quiet.sh 2>/dev/null"; }
    ];
  };
  # The production marker hooks, as the workspace-backend module contributes them.
  backendPolicy = backend:
    let
      surface = import ../lib/agent-surface-eval.nix { inherit lib; } {
        inherit pkgs;
        modules = [
          ../../modules/home/workspace-backend
          { martin.development.workspaceBackend = backend; }
        ];
      };
    in
    basePolicy // {
      add = basePolicy.add ++ surface.martin.agentSurface.claudeHooks.add;
      inherit (surface.martin.agentSurface.claudeHooks) remove;
    };
  rexSurface = import ../lib/agent-surface-eval.nix { inherit lib; } {
    inherit pkgs;
    modules = [ ../../modules/home/rex ];
  };
  rexPolicy = basePolicy // {
    add = basePolicy.add ++ rexSurface.martin.agentSurface.claudeHooks.add;
    inherit (rexSurface.martin.agentSurface.claudeHooks) remove;
  };
  mkOwnership = policy:
    import ../../modules/home/claude/settings-ownership.nix {
      inherit pkgs policy seed;
    };
  current = mkOwnership basePolicy;
  old = mkOwnership oldPolicy;
  retiredSeed = mkOwnership retiredSeedPolicy;
  worktrunk = mkOwnership (backendPolicy "worktrunk");
  dojjo = mkOwnership (backendPolicy "dojjo");
  hooksOld = mkOwnership hooksOldPolicy;
  hooksNew = mkOwnership hooksNewPolicy;
  hooksAsync = mkOwnership hooksAsyncPolicy;
  hooksDirect = mkOwnership hooksDirectPolicy;
  rex = mkOwnership rexPolicy;
  aiCliZshInit = pkgs.writeText "ai-cli-zsh-init.zsh"
    (import ../../modules/home/ai-cli.nix {
      inherit lib pkgs;
      config = { martin.piOmp.enable = false; };
    }).programs.zsh.initContent.content;
in
pkgs.runCommand "unit-claude-settings-ownership"
{ nativeBuildInputs = [ pkgs.bash pkgs.jq pkgs.coreutils pkgs.diffutils pkgs.zsh pkgs.gawk ]; }
  ''
    ${pkgs.bash}/bin/bash ${./claude-settings-ownership-test.sh} \
      ${current.command}/bin/claude-settings-ownership \
      ${old.command}/bin/claude-settings-ownership \
      ${current.command}/bin/claude-settings-ownership \
      ${retiredSeed.command}/bin/claude-settings-ownership \
      ${worktrunk.command}/bin/claude-settings-ownership \
      ${dojjo.command}/bin/claude-settings-ownership \
      ${hooksOld.command}/bin/claude-settings-ownership \
      ${hooksNew.command}/bin/claude-settings-ownership \
      ${hooksAsync.command}/bin/claude-settings-ownership \
      ${hooksDirect.command}/bin/claude-settings-ownership
    ${pkgs.bash}/bin/bash ${./rex-agent-context-test.sh} \
      ${rex.command}/bin/claude-settings-ownership \
      ${../../modules/home/rex/agent-context.sh}
    ${pkgs.bash}/bin/bash ${./claude-feature-env-test.sh} ${aiCliZshInit}
    touch $out
  ''
