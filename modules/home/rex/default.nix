_:

let
  vendorHook = flags: {
    event = "SessionStart";
    matcher = null;
    command = "/bin/sh -c 'rex __internal session-start --agent claude${flags} 2>/dev/null || true'";
  };
in
{
  xdg.configFile = {
    "rex/init.lua".source = ./init.lua;
    "rex/annotate.lua".source = ./annotate.lua;
  };

  home.file.".claude/hooks/rex-context" = {
    source = ./agent-context.sh;
    executable = true;
  };

  martin.agentSurface.claudeHooks = {
    add = [
      { event = "SessionStart"; matcher = ""; command = "$HOME/.claude/hooks/rex-context"; }
    ];
    remove = map vendorHook [ "" " --feature-session-naming=false" ];
  };
}
