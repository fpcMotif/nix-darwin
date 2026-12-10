{ config, lib, pkgs, ... }:

let
  enabled = config.martin.development.signpost;
  claudeHooks = [
    { event = "UserPromptSubmit"; matcher = ""; command = "$HOME/.claude/hooks/signpost"; }
  ];
  retiredHooks = [
    { event = "UserPromptSubmit"; matcher = ""; command = "$HOME/.claude/hooks/prompt-router"; }
  ];
in
{
  options.martin.development.signpost = lib.mkOption {
    type = lib.types.bool;
    default = false;
    example = true;
    description = ''
      Ask Gemini Decision 1 which skills and which code search (FFF, CodeDB,
      Vesalius) fit each Claude Code prompt, and add the answer as context.

      The hook reads GEMINI_API_KEY, then the Keychain item gemini-api-key.
      Without a key, on an API error, or after 2.5 seconds it adds nothing.
      Each call is logged to ~/.local/state/signpost/log.jsonl. Start
      Claude Code with SIGNPOST_OFF=1 to skip it without a rebuild.
    '';
  };

  config = lib.mkMerge [
    { martin.agentSurface.claudeHooks.${if enabled then "add" else "remove"} = claudeHooks; }
    { martin.agentSurface.claudeHooks.remove = retiredHooks; }

    (lib.mkIf enabled {
      home.file.".claude/hooks/signpost".source = lib.getExe pkgs.martin.signpost;
    })
  ];
}
