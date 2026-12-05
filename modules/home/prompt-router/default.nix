{ config, lib, pkgs, ... }:

let
  enabled = config.martin.development.promptRouter;
  claudeHooks = [
    { event = "UserPromptSubmit"; matcher = ""; command = "$HOME/.claude/hooks/prompt-router"; }
  ];
in
{
  options.martin.development.promptRouter = lib.mkOption {
    type = lib.types.bool;
    default = true;
    example = false;
    description = ''
      Ask Gemini Decision 1 which skills and which code search (FFF, CodeDB,
      Vesalius) fit each Claude Code prompt, and add the answer as context.

      The hook reads GEMINI_API_KEY, then the Keychain item gemini-api-key.
      Without a key, on an API error, or after 2.5 seconds it adds nothing.
      Each call is logged to ~/.local/state/prompt-router/log.jsonl. Start
      Claude Code with PROMPT_ROUTER_OFF=1 to skip it without a rebuild.
    '';
  };

  config = lib.mkMerge [
    { martin.agentSurface.claudeHooks.${if enabled then "add" else "remove"} = claudeHooks; }

    (lib.mkIf enabled {
      home.file.".claude/hooks/prompt-router".source = lib.getExe pkgs.martin.prompt-router;
    })
  ];
}
