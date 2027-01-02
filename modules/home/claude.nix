{ inputs, pkgs, lib, config, ... }:

let
  isDarwin = pkgs.stdenv.hostPlatform.isDarwin;

  homeDir = config.home.homeDirectory;

  inherit (config.martin.agentSurface) skillTargetDirs claudeHooks;

  # The same dirs as a quoted, absolute, space-separated shell list, for the
  # `for dir in …` loops in the activation sweeps below.
  skillTargetDirsSh = lib.concatMapStringsSep " " (d: ''"${homeDir}/${d}"'')
    (lib.attrValues skillTargetDirs);

  # An agent-skills `path` source uses IFD and breaks cross-platform
  # `nix flake check`, so local skills go through Skill placement instead.
  # Read from disk so no new skill dir is missed.
  localSkillIds = builtins.attrNames (lib.filterAttrs
    (name: type:
      type == "directory" && builtins.pathExists (./skills + "/${name}/SKILL.md"))
    (builtins.readDir ./skills));

  mkSkillTargetRm = ids: ''
    presentSkillPaths=()
    for dir in ${skillTargetDirsSh}; do
      for skill in ${lib.escapeShellArgs ids}; do
        if [ -e "$dir/$skill" ] || [ -L "$dir/$skill" ]; then presentSkillPaths+=("$dir/$skill"); fi
      done
    done
    if [ "''${#presentSkillPaths[@]}" -gt 0 ]; then rm -rf -- "''${presentSkillPaths[@]}"; fi
  '';

  # grep -lZ first: running jq+mv on every session file spawned O(sessions)
  # processes per switch. `cacheAction` sees `$skill` and `$dir`.
  mkSessionSweep = { ids, cacheAction }: lib.optionalString pkgs.stdenv.hostPlatform.isDarwin ''
    sessions="${homeDir}/Library/Application Support/Claude/local-agent-mode-sessions"
    if [ -d "$sessions" ]${lib.optionalString (ids == [ ]) " && false"}; then
      while IFS= read -r -d "" file; do
        tmp=$(mktemp)
        ${pkgs.jq}/bin/jq --argjson commands ${lib.escapeShellArg (builtins.toJSON (map (id: "anthropic-skills:${id}") ids))} '
          if (.slashCommands? | type) == "array" then
            .slashCommands = (.slashCommands - $commands)
          else
            .
          end
        ' "$file" > "$tmp" && mv "$tmp" "$file"
      done < <(${pkgs.findutils}/bin/find "$sessions" -type f -name "local_*.json" \
                 -exec ${pkgs.gnugrep}/bin/grep -lZ -F ${lib.concatMapStringsSep " " (id: "-e ${lib.escapeShellArg "anthropic-skills:${id}"}") ids} {} +)

      while IFS= read -r -d "" dir; do
        skill="''${dir##*/}"
        ${cacheAction}
      done < <(${pkgs.findutils}/bin/find "$sessions/skills-plugin" -type d \( ${lib.concatMapStringsSep " -o " (id: "-path ${lib.escapeShellArg "*/skills/${id}"}") ids} \) -print0 2>/dev/null || true)
    fi
  '';

  inherit (import ./claude/skill-curation.nix)
    mattpocockBuckets disabledMattpocockSkills leanExcludedMattpocockSkills
    removedSkillIds harnessProvidedSkillIds
    coworkSyncedSkills;
  excludedSkillIds = disabledMattpocockSkills ++ leanExcludedMattpocockSkills;
  uninstalledClaudePlugins = [
    "claude-md-management@claude-plugins-official"
    "code-review@claude-plugins-official"
    "skill-creator@claude-plugins-official"
    "gopls-lsp@claude-plugins-official"
    "rust-analyzer-lsp@claude-plugins-official"
    "expert-lsp@elixir-expert"
    "agent-skills@addy-agent-skills"
  ];
  # Park here (off but installed) to keep a plugin's cache and config.
  disabledClaudePlugins = [
    "typescript-lsp@claude-plugins-official"
    "flightdeck@claude-flightdeck"
    "review-watch@claude-code-mods"
    "context7@claude-plugins-official"
    "code-simplifier@claude-plugins-official"
    "interfaces@interfaces"
    "stately@stately"
    "semguard@semguard"
    "claude-platform@builtin"
    "elyx@elyx"
    autoresearchPluginId
    convexPluginId
    mattpocockPluginId
    pstackPluginId
  ] ++ lib.optionals (!coworkSyncedSkills.enable) [
    "cowork-plugin-management@synced"
    "cowork-plugin-management@knowledge-work-plugins"
    "figma@knowledge-work-plugins"
  ];
  # This module edits these plugins' caches, so it also owns their flag and
  # marketplace. Authors' marketplaces track upstream; claude-plugins-official
  # lags. Change one here, not via /plugin, or every skill lists twice.
  mattpocockPluginId = "mattpocock-skills@mattpocock";
  convexPluginId = "convex@convex";
  pstackPluginId = "pstack@cursor-plugins";
  autoresearchPluginId = "autoresearch@autoresearch";
  claudeManagedPlugins = {
    "plannotator@plannotator" = true;
    "swift-lsp@claude-plugins-official" = true;
  };
  mattpocockPluginEnabled = claudeManagedPlugins.${mattpocockPluginId} or false;
  pstackPluginEnabled = claudeManagedPlugins.${pstackPluginId} or false;
  claudeManagedMarketplaces = {
    mattpocock = { source = { source = "github"; repo = "mattpocock/skills"; }; autoUpdate = true; };
    convex = { source = { source = "github"; repo = "get-convex/convex-backend-skill"; }; autoUpdate = true; };
    cursor-plugins = { source = { source = "github"; repo = "cursor/plugins"; }; autoUpdate = true; };
    autoresearch = { source = { source = "github"; repo = "fpcMotif/pi-autoresearch"; }; autoUpdate = true; };
    plannotator = { source = { source = "github"; repo = "backnotprop/plannotator"; }; autoUpdate = true; };
  };
  # ~/.claude/plugins/cache keys each install as <marketplace>/<plugin>/<version>.
  pluginCacheDir = id:
    let parts = lib.splitString "@" id;
    in "${lib.last parts}/${lib.head parts}";

  autoresearchCommand = "exp";
  autoresearchSkillRenames = {
    "autoresearch-create" = "exp-create";
    "autoresearch-finalize" = "exp-finalize";
    "autoresearch-hooks" = "exp-hooks";
  };
  autoresearchTextRenames =
    (lib.mapAttrsToList (old: new: "s|${old}|${new}|g") autoresearchSkillRenames)
    ++ [
      "s|/autoresearch |/${autoresearchCommand} |g"
      "s|/autoresearch`|/${autoresearchCommand}`|g"
      ''s|\*\*LOOP FOREVER\.\*\* Never ask [^.]*\.|Keep running experiments without asking whether to continue; the Stop hook returns you after each turn.|''
      ''s|\*\*NEVER STOP unless interrupted or native recovery is exhausted\.\*\*|Stop only when interrupted or when native recovery is exhausted.|''
    ];

  userInvocableOnlyPluginDocs = [
    "${pluginCacheDir pstackPluginId}/*/skills/setup-pstack/SKILL.md"
    "${pluginCacheDir autoresearchPluginId}/*/commands/${autoresearchCommand}.md"
  ] ++ map
    (id: "${pluginCacheDir autoresearchPluginId}/*/skills/${id}/SKILL.md")
    (lib.attrValues autoresearchSkillRenames);

  # Memory is hand-curated, so auto-memory and its background consolidation
  # are pinned off every switch. Existing memory dirs stay on disk, unread.
  claudeMemorySettings = {
    autoMemoryEnabled = false;
    autoDreamEnabled = false;
  };

  # `sparsePaths` is a per-repo monorepo setting, so it stays out of here.
  claudeWorktreeSettings = {
    symlinkDirectories = [ "node_modules" ".venv" ".cache" ".claude/skills" ".agents/skills" ];
  };

  # === auto-compact windows ===
  # 400K caps the cost of late turns; Haiku stays within its cheaper 100K tier.
  # Leave CLAUDE_CODE_AUTO_COMPACT_WINDOW unset: it would override both.
  claudeAutoCompactSettings = [
    { path = [ "autoCompactWindow" ]; value = 400000; }
    { path = [ "modelSettings" "claude-haiku-5-5" "autoCompactWindow" ]; value = 100000; }
  ];

  # Owned in settings.json because it beats the /config value in ~/.claude.json.
  claudeWorkflowSettings = {
    workflowSizeGuideline = "medium";
  };

  # === permissions: nix-owned, authoritative ===
  # Rewritten every switch; a runtime-added rule not listed here is dropped.
  # Order is deny → ask → allow, first match wins, regardless of specificity.
  claudeAllowRules = [
    "Bash(lsof:*)"
    "Bash(xargs kill -9)"
    "Bash(nix:*)"
    "Bash(nix-build:*)"
    "Bash(nix-shell:*)"
    "Bash(home-manager:*)"
    "Bash(just:*)"
    "Bash(make:*)"
    "Bash(cargo:*)"
    "Bash(mbx:*)"
    "Bash(rustc:*)"
    "Bash(rustup:*)"
    "Bash(rustfmt:*)"
    "Bash(bun:*)"
    "Bash(bunx:*)"
    "Bash(pnpm:*)"
    "Bash(node:*)"
    "Bash(tsx:*)"
    "Bash(tsc:*)"
    "Bash(tsrs:*)"
    "Bash(deno:*)"
    "Bash(biome:*)"
    "Bash(prettier:*)"
    "Bash(eslint:*)"
    "Bash(vitest:*)"
    "Bash(uv:*)"
    "Bash(uvx:*)"
    "Bash(ruff:*)"
    "Bash(pytest:*)"
    "Bash(mypy:*)"
    "Bash(pyright:*)"
    "Bash(go:*)"
    "Bash(gofmt:*)"
    "Bash(swift:*)"
    "Bash(swiftc:*)"
    "Bash(fd:*)"
    "Bash(bfd:*)"
    "Bash(eza:*)"
    "Bash(blsd:*)"
    "Bash(bat:*)"
    "Bash(rg:*)"
    "Bash(bgrep:*)"
    "Bash(dust:*)"
    "Bash(bdu:*)"
    "Bash(procs:*)"
    "Bash(btm:*)"
    "Bash(delta:*)"
    "Bash(zoxide:*)"
    "Bash(jq:*)"
    "Bash(bjq:*)"
    "Bash(bawk:*)"
    "Bash(yq:*)"
    "Bash(ast-grep:*)"
    "Bash(sg:*)"
    "Bash(codedb:*)"
    "Bash(drafts-ledger:*)"
    "Bash(gh:*)"
    "Bash(git status:*)"
    "Bash(git diff:*)"
    "Bash(git log:*)"
    "Bash(git show:*)"
    "Bash(git branch:*)"
    "Bash(git stash list)"
    "Bash(mkdir:*)"
    "Bash(ln:*)"
    "Read(~/.claude/**)"
    "Edit(~/.claude/**)"
    "Read(~/.agents/**)"
    "mcp__fff__find_files"
    "mcp__fff__grep"
    "mcp__fff__multi_grep"
    "Bash(vesalius:*)"

    "Read(~/.claude.json)"
    "Read(~/.claude/projects/**/*.jsonl)"
    "Read(~/.claude/sessions/**)"
    "Read(~/.claude/session-env/**)"
    "Read(~/.claude/history.jsonl)"
    "Read(~/.zshrc)"
    "Read(~/.zshenv)"
    "Read(~/.zprofile)"
    "Read(~/.bashrc)"
    "Read(~/.bash_profile)"
    "Read(~/.zsh_history)"
    "Read(~/.bash_history)"
    "Read(~/.viminfo)"
    "Read(~/.zsh_sessions/**)"
    "Bash(zed:*)"
    "Bash(zed-nightly:*)"
    "Read(~/.config/zed/**)"
    "Edit(~/.config/zed/**)"
  ] ++ lib.optionals isDarwin [
    # macOS-only commands and home paths stay out of Linux settings and
    # activation scripts.
    "Bash(darwin-rebuild:*)"
    "Bash(xcrun:*)"
    "Read(~/Library/Application Support/Claude/config.json)"
    "Read(~/Library/**)"
  ];

  # Credential stores and whole-tree wipes are denied outright.
  # Plugin-skill denies come from deniedPluginSkills.
  claudeDenyRules = [
    "Bash(rm -rf /)"
    "Bash(rm -rf ~)"
    "Read(~/.ssh/**)"
    "Read(~/.aws/**)"
    "Read(~/.gnupg/**)"
    "Read(**/*.pem)"
    "Read(~/.netrc)"
    "Read(~/.npmrc)"
    "Read(~/.pypirc)"
    "Read(~/.docker/config.json)"
    "Read(~/.config/gh/**)"
  ] ++ lib.optionals isDarwin [
    "Read(~/Library/Keychains/**)"
    "Edit(~/Library/**)"
  ];

  # Prompt before touching personal dirs, force-push, .env files, or shell RCs.
  # No home-wide catch-all: `~/.*` would also match ~/.claude and shadow every
  # dotfile allow, and rule globs have no exceptions.
  claudeAskRules = [
    "Bash(git push --force:*)"
    "Bash(git push -f:*)"
    "Read(**/.env)"
    "Read(**/.env.*)"
    "Edit(~/.zshrc)"
    "Edit(~/.zshenv)"
    "Edit(~/.zprofile)"
    "Edit(~/.bashrc)"
    "Edit(~/.bash_profile)"
    "Read(~/Documents/**)"
    "Edit(~/Documents/**)"
    "Read(~/Downloads/**)"
    "Edit(~/Downloads/**)"
    "Read(~/Movies/**)"
    "Edit(~/Movies/**)"
    "Read(~/Music/**)"
    "Edit(~/Music/**)"
    "Read(~/Pictures/**)"
    "Edit(~/Pictures/**)"
    "Read(~/Public/**)"
    "Edit(~/Public/**)"
  ] ++ lib.optionals isDarwin [
    "Read(~/Applications/**)"
    "Edit(~/Applications/**)"
  ];

  # The declaration below owns this exact object, including the plugin-skill
  # deny rules. Keeping one value avoids competing writers and rewrite loops.
  claudePermissions = {
    defaultMode = "bypassPermissions";
    allow = claudeAllowRules;
    deny = lib.unique (claudeDenyRules ++ deniedPluginSkills ++ deniedPluginMcpServers);
    ask = claudeAskRules;
  };

  # Claude sees these ids in both the bundle and the mattpocock plugin. The
  # plugin copy wins, so skillOverrides hides the bundle copy in Claude only;
  # other agents keep the bundle. verify-agent-skills.sh checks the plugin has each.
  pluginProvidedSkillIds = config.martin.agentSurface.bundleSkills.pluginProvidedIds;
  pstackPluginSkillIds = builtins.attrNames pstackDrvs;
  pluginOmittedSkillIds =
    lib.optionals mattpocockPluginEnabled pluginProvidedSkillIds
    ++ lib.optionals pstackPluginEnabled pstackPluginSkillIds;
  claudeHiddenSkillIds = harnessProvidedSkillIds;
  # Servers every project .mcp.json may declare but no session loads on its own.
  # The CLI stays on PATH; summon the server per project with
  # `claude mcp add-json NAME '{"command":...}' -s local` when it is actually needed.
  claudeRejectedMcpjsonServers = [ "traits" ];
  claudeOffSkillIds = config.martin.agentSurface.skillPlacement.offIds.claude;
  claudeUserInvocableOnlySkillIds = [
    "dataviz"
    "claude-api"
    "update-config"
    "claude-approvals"
    "steward"
    "ship-local"
    "plugin-authoring"
    "workflow-authoring"
    "keybindings-help"
    "fewer-permission-prompts"
    "init"
    "security-review"
    "artifact-capabilities"
  ];

  # Plugin skills to block outright. skillOverrides ignores plugin skills, so
  # claudePrunePluginSkills unlists them every switch and a deny rule refuses
  # them after a plugin update, before the next switch.
  idleClaudePluginSkills = {
    "claude-community/html-plan" = [ "html-plan" ];
    ${pluginCacheDir pstackPluginId} = [ "teach" "poteto-help" ];
    "stately/stately" = [
      "model-based-testing"
      "readme"
      "state-management"
      "xstate-v5"
      "xstate-v6"
    ];
  };
  deniedAnthropicSkillIds = [
    "pptx"
    "xlsx"
    "docx"
    "pdf-reading"
    "pdf"
    "frontend-design"
    "explain-usage"
    "consolidate-memory"
    "setup-claude"
    "setup-cowork"
  ];
  deniedPluginSkills = map (id: "Skill(mattpocock-skills:${id})") excludedSkillIds
    ++ map (id: "Skill(anthropic-skills:${id})") deniedAnthropicSkillIds
    ++ lib.concatLists (lib.mapAttrsToList
    (dir: ids: map (id: "Skill(${baseNameOf dir}:${id})") ids)
    idleClaudePluginSkills);
  deniedPluginMcpServers = [
    "mcp__plugin_marketing_figma"
    "mcp__claude_ai_Claude_Docs__*"
    "mcp__claude_ai_Cloudflare_Developer_Platform__*"
    "mcp__claude_ai_Gmail__*"
    "mcp__claude_ai_Google_Calendar__*"
    "mcp__claude_ai_Google_Drive__*"
    "mcp__claude_ai_HyperFrames_by_HeyGen__*"
    "mcp__claude_ai_Linear__*"
    "mcp__claude_ai_Lovable__*"
    "mcp__claude_ai_Microsoft_365__*"
    "mcp__claude_ai_Sentry__*"
    "mcp__tldraw__*"
    "mcp__Claude_Docs__*"
    "mcp__Control_Chrome__*"
    "mcp__local_Control_Chrome__*"
  ];

  betterGithubOriginal = builtins.readFile (inputs.better-github-skill + "/SKILL.md");
  betterGithubSkillText =
    let
      rewritten = lib.replaceStrings
        [
          ''description: "GitHub work through gh, plus scripts for what raw gh fumbles: one-call PR snapshots, review threads with their resolved state, and a failing CI run down to its log lines. Use when inspecting or babysitting a PR, reading a review, or finding out why CI is red."''
        ]
        [
          ''description: "GitHub PR snapshots, review threads, CI drilldown, and safe PR watching via gh."''
        ]
        betterGithubOriginal;
    in
    assert lib.assertMsg (rewritten != betterGithubOriginal)
      "betterGithubSkillText failed to match upstream SKILL.md description";
    rewritten;
  betterGithubDrv = pkgs.runCommandLocal "better-github-skill-slim" { } ''
    mkdir -p "$out"
    for f in ${inputs.better-github-skill}/*; do
      fname="$(basename "$f")"
      if [ "$fname" != "SKILL.md" ]; then
        ln -s "$f" "$out/$fname"
      fi
    done
    cp ${pkgs.writeText "SKILL.md" betterGithubSkillText} "$out/SKILL.md"
    chmod 0444 "$out/SKILL.md"
  '';

  pstack = import ./claude/pstack.nix {
    inherit lib pkgs inputs;
    inherit (config.martin.development) docLock;
  };
  inherit (pstack) pstackModelsSheet pstackModelsSheetPi pstackModelsSheetTiers pstackDrvs;

  # The pstack plugin updates itself outside Nix, so no flake check sees it.
  # This scans each new plugin version once against the shell guard.
  pstackPluginScan = pkgs.writeShellApplication {
    name = "pstack-plugin-scan";
    runtimeInputs = [ pkgs.bash pkgs.jq pkgs.gnugrep pkgs.gawk pkgs.coreutils pkgs.fd pkgs.zoxide ];
    text = ''
      plugin=$(jq -r '.plugins["${pstackPluginId}"][0].installPath // empty' "$HOME/.claude/plugins/installed_plugins.json")
      [ -d "$plugin" ] || { echo "pstack-plugin-scan: ${pstackPluginId} is not installed"; exit 0; }
      stamp="$HOME/.cache/pstack-plugin-scan/$(basename "$plugin").ok"
      [ -f "$stamp" ] && exit 0
      echo "=== $(date '+%Y-%m-%d %H:%M:%S') scanning $plugin ==="
      mapfile -t docs < <(fd -e md . "$plugin")
      if bash ${../../tests/unit/pstack-commands-test.sh} ${pkgs.martin.claude-hooks}/bin/shell-guard "''${docs[@]}"; then
        mkdir -p "$(dirname "$stamp")" && touch "$stamp"
      else
        /usr/bin/osascript -e 'display notification "pstack plugin tells Claude to run a command the shell guard denies. See ~/Library/Logs/pstack-plugin-scan.log" with title "pstack plugin scan"'
        exit 1
      fi
    '';
  };

  # Defaults only: a value already in settings.json wins.
  claudeSeedEnv = {
    API_TIMEOUT_MS = "3000000";
    CLAUDE_CODE_NEW_INIT = "1";
    CLAUDE_CODE_NO_FLICKER = "1";
    CLAUDE_AUTO_BACKGROUND_TASKS = "1";
    CLAUDE_CODE_SUBAGENT_MODEL = "sonnet";
    CLAUDE_CODE_DISABLE_ARTIFACT = "1";
    CLAUDE_CODE_FORK_SUBAGENT = "1";
    CLAUDE_CODE_ENABLE_FINE_GRAINED_TOOL_STREAMING = "1";
    ENABLE_PROMPT_CACHING_1H = "1";
    CLAUDE_CODE_MAX_OUTPUT_TOKENS = "64000";
    # Below ~300 lines, a denied read costs more than reading the file.
    RIPGREP_CONFIG_PATH = "${homeDir}/.config/ripgrep/agent-config";
    READ_GUARD_MAX_LINES = "300";
    ARTIFACTS_OPEN = "0";
    CODEDB_NO_AUTO_UPDATE = "1";
    CODEDB_INSTALL_DEEPWIKI = "0";
  };

  claudeHookBins = [ "pre-bash" "read-guard" "browser-file-guard" "context-handoff" "shell-routing" "agent-guard" "repl-cap" "repl-guard" "task-sweep" ];
  claudeGuardHooks = [
    { event = "PreToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/pre-bash"; }
    { event = "PreToolUse"; matcher = "Read"; command = "$HOME/.claude/hooks/read-guard"; }
    { event = "PreToolUse"; matcher = "Agent|Task"; command = "$HOME/.claude/hooks/agent-guard"; }
    { event = "PreToolUse"; matcher = "REPL"; command = "$HOME/.claude/hooks/repl-guard"; }
    { event = "PostToolUse"; matcher = "REPL"; command = "$HOME/.claude/hooks/repl-cap"; }
    { event = "Stop"; matcher = ""; command = "$HOME/.claude/hooks/task-sweep"; }
    { event = "PreToolUse"; matcher = "mcp__Claude_Browser__preview_start|mcp__Claude_Browser__navigate|mcp__Claude_Browser__browser_batch"; command = "$HOME/.claude/hooks/browser-file-guard"; }
    { event = "SessionStart"; matcher = "compact"; command = "$HOME/.claude/hooks/context-handoff resume"; }
    { event = "SessionStart"; matcher = "startup|clear|compact"; command = "$HOME/.claude/hooks/shell-routing"; }
    { event = "SubagentStart"; matcher = ""; command = "$HOME/.claude/hooks/shell-routing"; }
  ] ++ claudeHooks.add;
  retiredClaudeHooks = [
    { event = "PreToolUse"; matcher = "mcp__vesalius__.*"; command = "$HOME/.claude/hooks/vesalius-language-guard"; }
    { event = "SessionEnd"; matcher = "clear"; command = "$HOME/.claude/hooks/context-handoff save"; }
    { event = "SessionStart"; matcher = "clear|compact"; command = "$HOME/.claude/hooks/context-handoff resume"; }
    { event = "PreToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/search-guard.sh"; }
    { event = "PreToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/shell-guard.sh"; }
    { event = "PreToolUse"; matcher = "mcp__Claude_Browser__preview_start|mcp__Claude_Browser__navigate|mcp__Claude_Browser__browser_batch"; command = "$HOME/.claude/hooks/browser-file-guard.sh"; }
    { event = "PreToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/pr-body-guard.sh"; }
    { event = "PreToolUse"; matcher = "mcp__vesalius__.*"; command = "$HOME/.claude/hooks/vesalius-language-guard.sh"; }
    { event = "SessionEnd"; matcher = "clear"; command = "$HOME/.claude/hooks/context-handoff.sh save"; }
    { event = "SessionStart"; matcher = "clear|compact"; command = "$HOME/.claude/hooks/context-handoff.sh resume"; }
    { event = "SessionStart"; matcher = "startup|clear|compact"; command = "$HOME/.claude/hooks/shell-routing.sh"; }
    { event = "PostToolUse"; matcher = "Edit"; command = "$HOME/.claude/hooks/edit-batch-nudge.sh"; }
    { event = "PreToolUse"; matcher = "Read"; command = "$HOME/.claude/hooks/read-guard.sh"; }
    { event = "PreToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/codedb-block-legacy.sh"; }
    { event = "PostToolUse"; matcher = "Bash"; command = "$HOME/.claude/hooks/auto-verify-edit.sh"; }
    { event = "PostToolUseFailure"; matcher = "Bash"; command = "$HOME/.claude/hooks/auto-log-error.sh"; }
    { event = "PreCompact"; matcher = ""; command = "$HOME/.claude/hooks/pre-compact-save.sh"; }
    { event = "UserPromptSubmit"; matcher = ""; command = "$HOME/.claude/hooks/doc-lock.sh grant"; }
    { event = "PreToolUse"; matcher = "Edit|Write|MultiEdit"; command = "$HOME/.claude/hooks/doc-lock.sh edit"; }
    { event = "SessionStart"; matcher = ""; command = "$HOME/.claude/hooks/search-warmup.sh"; }
    { event = "SessionStart"; matcher = ""; command = "$HOME/.claude/hooks/codedb-warmup.sh"; }
    { event = "SessionStart"; matcher = "compact"; command = "$HOME/.claude/hooks/post-compact-reload.sh"; }
  ];
  directHook = import ./claude/direct-hook.nix { inherit lib; };
  claudeSettingsSeed = pkgs.writeText "claude-settings-seed.json" (builtins.toJSON {
    env = claudeSeedEnv;
    permissions = claudePermissions;
    enabledMcpjsonServers = [ ];
    disabledMcpjsonServers = claudeRejectedMcpjsonServers;
    disableBundledSkills = true;
    disableWorkflows = true;
    disableArtifact = true;
    enabledPlugins = {
      "swift-lsp@claude-plugins-official" = true;
      "code-simplifier@claude-plugins-official" = false;
      "typescript-lsp@claude-plugins-official" = false;
      "context7@claude-plugins-official" = false;
      "interfaces@interfaces" = false;
      "stately@stately" = false;
      "convex@convex" = false;
      "mattpocock-skills@mattpocock" = false;
      "pstack@cursor-plugins" = false;
    } // claudeManagedPlugins;
    extraKnownMarketplaces = {
      "interfaces" = {
        source = {
          source = "github";
          repo = "jakubkrehel/skills";
        };
        autoUpdate = true;
      };
    } // claudeManagedMarketplaces;
    autoMemoryEnabled = false;
    autoDreamEnabled = false;
    worktree = claudeWorktreeSettings;
    skipDangerousModePermissionPrompt = true;
    inputNeededNotifEnabled = true;
    agentPushNotifEnabled = true;
    disableDeepLinkRegistration = "disable";
    disableRemoteControl = false;
  });
  claudeOwnedSettings = {
    own = [
      { path = [ "permissions" "allow" ]; value = claudePermissions.allow; }
      { path = [ "permissions" "deny" ]; value = claudePermissions.deny; }
      { path = [ "permissions" "ask" ]; value = claudePermissions.ask; }
      { path = [ "permissions" "defaultMode" ]; value = claudePermissions.defaultMode; }
      { path = [ "disableDeepLinkRegistration" ]; value = "disable"; }
      { path = [ "statusLine" "type" ]; value = "command"; }
      { path = [ "statusLine" "command" ]; value = "${homeDir}/.claude/statusline"; }
      { path = [ "env" "CLAUDE_CODE_EXPERIMENTAL_CODE_MODE" ]; value = "1"; }
      { path = [ "env" "BASH_DEFAULT_TIMEOUT_MS" ]; value = "15000"; }
      { path = [ "env" "DISABLE_TELEMETRY" ]; value = "1"; }
      { path = [ "env" "DISABLE_ERROR_REPORTING" ]; value = "1"; }
      { path = [ "env" "CLAUDE_CODE_DISABLE_FEEDBACK_SURVEY" ]; value = "1"; }
      { path = [ "env" "ANTHROPIC_DEFAULT_OPUS_MODEL" ]; value = "claude-opus-5-6"; }
      { path = [ "env" "ANTHROPIC_DEFAULT_SONNET_MODEL" ]; value = "claude-sonnet-5-6"; }
      { path = [ "claudeMdExcludes" ]; value = [ "${homeDir}/AGENTS.md" "${homeDir}/devv/AGENTS.md" ]; }
      { path = [ "enabledMcpjsonServers" ]; value = [ ]; }
      { path = [ "disabledMcpjsonServers" ]; value = claudeRejectedMcpjsonServers; }
    ]
    ++ map (id: { path = [ "skillOverrides" id ]; value = "off"; }) claudeOffSkillIds
    ++ map (id: { path = [ "skillOverrides" id ]; value = "user-invocable-only"; }) claudeUserInvocableOnlySkillIds
    ++ map (id: { path = [ "enabledPlugins" id ]; value = false; }) disabledClaudePlugins
    ++ lib.mapAttrsToList (id: value: { path = [ "enabledPlugins" id ]; inherit value; }) claudeManagedPlugins
    ++ lib.mapAttrsToList (name: value: { path = [ "extraKnownMarketplaces" name ]; inherit value; }) claudeManagedMarketplaces
    ++ lib.mapAttrsToList (key: value: { path = [ key ]; inherit value; }) claudeMemorySettings
    ++ lib.mapAttrsToList (key: value: { path = [ key ]; inherit value; }) claudeWorkflowSettings
    ++ lib.mapAttrsToList (key: value: { path = [ "worktree" key ]; inherit value; }) claudeWorktreeSettings
    ++ claudeAutoCompactSettings
    ++ lib.optionals (!coworkSyncedSkills.enable) [
      { path = [ "syncClaudeAiSkills" ]; value = false; }
      { path = [ "syncClaudeAiPlugins" ]; value = false; }
    ];
    default = lib.mapAttrsToList (key: value: { path = [ "env" key ]; inherit value; }) claudeSeedEnv
      ++ [
      { path = [ "disableRemoteControl" ]; value = false; }
      { path = [ "disableBundledSkills" ]; value = true; }
      { path = [ "disableWorkflows" ]; value = true; }
      { path = [ "disableArtifact" ]; value = true; }
    ];
    retire = [
      { path = [ "env" "BASH_MAX_TIMEOUT_MS" ]; value = "600000"; }
    ];
    add = map directHook claudeGuardHooks;
    remove = builtins.filter (hook: directHook hook != hook) claudeGuardHooks
      ++ claudeHooks.remove ++ map directHook claudeHooks.remove ++ retiredClaudeHooks;
  };
  claudeSettingsOwnership = import ./claude/settings-ownership.nix {
    inherit pkgs;
    policy = claudeOwnedSettings;
    seed = claudeSettingsSeed;
  };
in
{
  # `.local/bin/claude` is a stable user-PATH binary that survives store-path
  # churn so macOS TCC and editor integrations don't re-prompt every switch.
  martin.agentSurface.skills =
    lib.genAttrs localSkillIds (id: { source = ./skills + "/${id}"; audience = "pickers"; })
    // lib.mapAttrs
      (_: drv: {
        source = drv;
        audience = if pstackPluginEnabled then "pickers-outside-claude" else "pickers";
      })
      pstackDrvs
    // { better-github-skill = { source = betterGithubDrv; audience = "pickers"; }; };

  home.packages = [ pstack.pstackCheckPlaybooks ];

  programs.zsh.initContent = lib.mkAfter ''
    if [[ -n $CLAUDECODE || ! -t 1 ]]; then
      unalias ls 2>/dev/null || :
    fi
  '';

  martin.agentSurface.bundleSkills.includeClaude = !mattpocockPluginEnabled;
  martin.agentSurface.skillsOff.claude = claudeHiddenSkillIds;

  home.file =
    {
      ".codedb/no-hooks".text = "";

      # Curation lists for scripts/verify-agent-skills.sh, so it never restates
      # them. Covers every picker dir; regenerated every switch.
      ".config/agent-skills/manifest.json".source =
        pkgs.writeText "agent-skills-manifest.json" (builtins.toJSON {
          targetDirs = lib.attrValues skillTargetDirs;
          bundled = pluginProvidedSkillIds;
          localSkills = localSkillIds;
          claudeHidden = claudeOffSkillIds;
          pluginProvided = pluginProvidedSkillIds;
          pluginOmitted = pluginOmittedSkillIds;
          pstackProvided = pstackPluginSkillIds;
          inherit pstackPluginId;
          excluded = lib.unique (excludedSkillIds ++ removedSkillIds);
          deniedPluginSkills = excludedSkillIds;
          pluginId = mattpocockPluginId;
        });

      ".local/bin/claude".source = pkgs.claude-code + "/bin/claude";
      ".local/bin/adeck" = {
        text = ''
          #!/bin/sh
          exec bun "$HOME/.agents/skills/artifacts/app/adeck.cjs" "$@"
        '';
        executable = true;
      };
      ".claude/statusline".source = "${pkgs.martin.claude-hooks}/bin/statusline";

      ".claude/pstack-models.md".source = pstackModelsSheet;
      # The two other roots that read a sheet. Which role binds where, why
      # Antigravity and OMP get none, and the one OpenCode step left to the
      # user: claude/pstack-roots.md.
      ".pi/agent/pstack-models.md".source = pstackModelsSheetPi;
      ".config/opencode/pstack-models.md".source = pstackModelsSheetTiers;
      ".agents/playbooks/feature-ext.md".source = ./claude/playbooks/feature-ext.md;
      ".agents/playbooks/bug-fix-ext.md".source = ./claude/playbooks/bug-fix-ext.md;
      ".agents/playbooks/opening-a-pr-ext.md".source = ./claude/playbooks/opening-a-pr-ext.md;
      ".agents/playbooks/autonomous-ext.md".source = ./claude/playbooks/autonomous-ext.md;
      ".claude/mods/jev-traits".source = ./claude/mods/jev-traits;
      ".claude/mods/jev-report".source = ./claude/mods/jev-report;
      ".config/ripgrep/agent-config".source = ./claude/ripgrep/agent-config;
    } // lib.genAttrs' claudeHookBins (bin: lib.nameValuePair ".claude/hooks/${bin}" { source = "${pkgs.martin.claude-hooks}/bin/${bin}"; })
    // lib.optionalAttrs (!pstackPluginEnabled) {
      ".claude/agents/poteto-agent.md".source = pkgs.writeText "poteto-agent.md" (pstack.pstackAgentText "poteto-agent.md");
    };

  home.activation.claudePruneRemovedSkills = lib.hm.dag.entryAfter [ "writeBoundary" ] ''
    if [ -n "''${DRY_RUN:-}" ]; then
      echo "claude-prune-removed-skills: would prune removed skills: ${lib.escapeShellArgs removedSkillIds}" >&2
    else
      ${mkSkillTargetRm removedSkillIds}
      ${mkSessionSweep { ids = removedSkillIds; cacheAction = ''rm -rf -- "$dir"''; }}
    fi
  '';

  # The external `skills` CLI reinstalls excluded ids as real dirs. After
  # linkGeneration, so no link re-creates them after the sweep.
  home.activation.claudePruneExcludedSkills = lib.hm.dag.entryAfter [ "linkGeneration" ] ''
    if [ -n "''${DRY_RUN:-}" ]; then
      echo "claude-disable-skills: would remove ${lib.escapeShellArgs excludedSkillIds} from every picker dir" >&2
    else
      ${mkSkillTargetRm excludedSkillIds}
      ${mkSessionSweep {
        ids = disabledMattpocockSkills;
        cacheAction = ''
          parent="$(${pkgs.coreutils}/bin/dirname "$dir")"
          disabled="$parent/../skills-disabled"
          mkdir -p "$disabled"
          rm -rf -- "$disabled/$skill"
          mv -- "$dir" "$disabled/$skill"
        '';
      }}
    fi
  '';

  # === Plugin-manifest prune: the only way to unlist a plugin skill ===
  # Dropping an id from the cached manifest's `skills` array stops it loading.
  # A plugin update rewrites the cache, so this reruns every switch.
  home.activation.claudePrunePluginSkills = lib.hm.dag.entryAfter [ "writeBoundary" ] ''
    cache="${homeDir}/.claude/plugins/cache/${pluginCacheDir mattpocockPluginId}"
    for manifest in "$cache"/*/.claude-plugin/plugin.json; do
      [ -f "$manifest" ] || continue
      tmp=$(mktemp)
      if ${pkgs.jq}/bin/jq \
          --argjson buckets ${lib.escapeShellArg (builtins.toJSON mattpocockBuckets)} \
          --argjson ids ${lib.escapeShellArg (builtins.toJSON excludedSkillIds)} '
            .skills = ((.skills // [])
              | map(select(
                  (split("/") | .[-2]) as $b
                  | (split("/") | last) as $id
                  | (($buckets | index($b)) != null) and (($ids | index($id)) == null)
                )))
          ' "$manifest" > "$tmp" && ! ${pkgs.diffutils}/bin/cmp -s "$tmp" "$manifest"; then
        if [ -n "''${DRY_RUN:-}" ]; then
          echo "claude-prune-plugin-skills: would drop ${lib.escapeShellArgs excludedSkillIds} from $manifest" >&2
          rm -f -- "$tmp"
        else
          mv -- "$tmp" "$manifest"
          echo "claude-prune-plugin-skills: dropped ${lib.escapeShellArgs excludedSkillIds} from $manifest" >&2
        fi
      else
        rm -f -- "$tmp"
      fi
    done
      ${lib.concatStrings (lib.mapAttrsToList (dir: ids: ''
      for version in "${homeDir}/.claude/plugins/cache/${dir}"/*; do
        for id in ${lib.escapeShellArgs ids}; do
          src="$version/skills/$id"
          [ -f "$src/SKILL.md" ] || continue
          if [ -n "''${DRY_RUN:-}" ]; then
            echo "claude-prune-plugin-skills: would move $src to skills-disabled" >&2
          else
            mkdir -p "$version/skills-disabled"
            rm -rf -- "$version/skills-disabled/$id"
            mv -- "$src" "$version/skills-disabled/$id"
            echo "claude-prune-plugin-skills: moved $src to skills-disabled" >&2
          fi
        done
      done
    '') idleClaudePluginSkills)}
    installed_json="${homeDir}/.claude/plugins/installed_plugins.json"
    for pid in ${lib.escapeShellArgs uninstalledClaudePlugins}; do
      if [ -f "$installed_json" ] && ${pkgs.jq}/bin/jq -e --arg p "$pid" '.plugins[$p] != null' "$installed_json" >/dev/null 2>&1; then
        if [ -n "''${DRY_RUN:-}" ]; then
          echo "claude-prune-plugin-skills: would uninstall $pid" >&2
        elif [ -x "${pkgs.claude-code}/bin/claude" ]; then
          "${pkgs.claude-code}/bin/claude" plugin uninstall -s user "$pid" >/dev/null 2>&1 || true
        fi
      fi
    done
    ${lib.concatStrings (map (pid: ''
      if [ -d "${homeDir}/.claude/plugins/cache/${pluginCacheDir pid}" ]; then
        if [ -n "''${DRY_RUN:-}" ]; then
          echo "claude-prune-plugin-skills: would remove cache for ${pid}" >&2
        else
          rm -rf -- "${homeDir}/.claude/plugins/cache/${pluginCacheDir pid}"
        fi
      fi
    '') uninstalledClaudePlugins)}
    for version in "${homeDir}/.claude/plugins/cache/${pluginCacheDir convexPluginId}"/*; do
      [ -d "$version/skills-disabled" ] || continue
      for sdir in "$version/skills-disabled"/*; do
        [ -d "$sdir" ] || continue
        sname=$(basename "$sdir")
        if [ -n "''${DRY_RUN:-}" ]; then
          echo "claude-prune-plugin-skills: would restore $sdir to $version/skills/$sname" >&2
        else
          mkdir -p "$version/skills"
          rm -rf -- "$version/skills/$sname"
          mv -- "$sdir" "$version/skills/$sname"
        fi
      done
      if [ -z "''${DRY_RUN:-}" ]; then
        rmdir "$version/skills-disabled" 2>/dev/null || true
      fi
    done
    for version in "${homeDir}/.claude/plugins/cache/${pluginCacheDir autoresearchPluginId}"/*; do
      [ -d "$version" ] || continue
      ${lib.concatStrings (lib.mapAttrsToList (old: new: ''
        if [ -d "$version/skills/${old}" ]; then
          if [ -n "''${DRY_RUN:-}" ]; then
            echo "claude-prune-plugin-skills: would rename $version/skills/${old} to ${new}" >&2
          else
            rm -rf -- "$version/skills/${new}"
            mv -- "$version/skills/${old}" "$version/skills/${new}"
            echo "claude-prune-plugin-skills: renamed $version/skills/${old} to ${new}" >&2
          fi
        fi
      '') autoresearchSkillRenames)}
      if [ -f "$version/commands/autoresearch.md" ]; then
        if [ -n "''${DRY_RUN:-}" ]; then
          echo "claude-prune-plugin-skills: would rename $version/commands/autoresearch.md to ${autoresearchCommand}.md" >&2
        else
          mv -- "$version/commands/autoresearch.md" "$version/commands/${autoresearchCommand}.md"
          echo "claude-prune-plugin-skills: renamed $version/commands/autoresearch.md to ${autoresearchCommand}.md" >&2
        fi
      fi
      [ -z "''${DRY_RUN:-}" ] || continue
      for md in "$version/commands/${autoresearchCommand}.md" "$version"/skills/*/SKILL.md; do
        [ -f "$md" ] || continue
        tmp=$(mktemp)
        if ${pkgs.gnused}/bin/sed ${lib.concatMapStringsSep " " (e: "-e ${lib.escapeShellArg e}") autoresearchTextRenames} "$md" > "$tmp" \
            && ! ${pkgs.diffutils}/bin/cmp -s "$tmp" "$md"; then
          mv -- "$tmp" "$md"
          echo "claude-prune-plugin-skills: renamed autoresearch ids in $md" >&2
        else
          rm -f -- "$tmp"
        fi
      done
    done
    for locked_md in ${lib.concatStringsSep " " (map (p: ''"${homeDir}/.claude/plugins/cache/"${p}'') userInvocableOnlyPluginDocs)}; do
      [ -f "$locked_md" ] || continue
      ${pkgs.gnugrep}/bin/grep -q '^disable-model-invocation: true' "$locked_md" && continue
      if [ -n "''${DRY_RUN:-}" ]; then
        echo "claude-prune-plugin-skills: would mark $locked_md disable-model-invocation" >&2
      else
        tmp=$(mktemp)
        ${pkgs.gawk}/bin/awk 'NR==1 && /^---$/ { print; print "disable-model-invocation: true"; next } { print }' "$locked_md" > "$tmp" && mv -- "$tmp" "$locked_md"
        echo "claude-prune-plugin-skills: marked $locked_md disable-model-invocation" >&2
      fi
    done
    ${lib.optionalString (!coworkSyncedSkills.enable) ''
      for manifest in "${homeDir}/.claude/plugins/synced"/*/manifest.json; do
        [ -f "$manifest" ] || continue
        tmp=$(mktemp)
        if ${pkgs.jq}/bin/jq '.plugins = []' "$manifest" > "$tmp" && ! ${pkgs.diffutils}/bin/cmp -s "$tmp" "$manifest"; then
          if [ -n "''${DRY_RUN:-}" ]; then
            echo "claude-prune-plugin-skills: would clear synced plugins in $manifest" >&2
            rm -f -- "$tmp"
          else
            mv -- "$tmp" "$manifest"
            echo "claude-prune-plugin-skills: cleared synced plugins in $manifest" >&2
          fi
        else
          rm -f -- "$tmp"
        fi
      done
      for pdir in "${homeDir}/.claude/plugins/synced"/*/*; do
        [ -d "$pdir" ] || continue
        for sgroup in skills skills-figquery workflow-skills; do
          [ -d "$pdir/$sgroup" ] || continue
          if [ -n "''${DRY_RUN:-}" ]; then
            echo "claude-prune-plugin-skills: would move $pdir/$sgroup to $pdir/''${sgroup}-disabled" >&2
          else
            rm -rf -- "$pdir/''${sgroup}-disabled"
            mv -- "$pdir/$sgroup" "$pdir/''${sgroup}-disabled"
          fi
        done
      done
      if [ -d "${homeDir}/.claude/skills/synced" ]; then
        if [ -n "''${DRY_RUN:-}" ]; then
          echo "claude-prune-plugin-skills: would move ~/.claude/skills/synced to ~/.claude/skills-synced-disabled" >&2
        else
          rm -rf -- "${homeDir}/.claude/skills-synced-disabled"
          mv -- "${homeDir}/.claude/skills/synced" "${homeDir}/.claude/skills-synced-disabled"
        fi
      fi
      if [ -d "${homeDir}/.claude/skills/.trash" ]; then
        if [ -n "''${DRY_RUN:-}" ]; then
          echo "claude-prune-plugin-skills: would remove ~/.claude/skills/.trash" >&2
        else
          rm -rf -- "${homeDir}/.claude/skills/.trash"
        fi
      fi
    ''}
  '';

  launchd.agents.pstack-plugin-scan = lib.mkIf (pkgs.stdenv.hostPlatform.isDarwin && pstackPluginEnabled) {
    enable = true;
    config = {
      ProgramArguments = [ (lib.getExe pstackPluginScan) ];
      StartCalendarInterval = { Hour = 9; Minute = 30; };
      RunAtLoad = true;
      ProcessType = "Background";
      LowPriorityIO = true;
      StandardOutPath = "${homeDir}/Library/Logs/pstack-plugin-scan.log";
      StandardErrorPath = "${homeDir}/Library/Logs/pstack-plugin-scan.log";
    };
  };

  home.activation.claudeSettingsOwnership =
    assert lib.elem "Read(~/.ssh/**)" claudePermissions.deny;
    assert claudePermissions.defaultMode == "bypassPermissions";
    assert !(
      builtins.any
        (entry: entry.path == [ "env" "CLAUDE_CODE_EXPERIMENTAL_CODE_MODE" ] && entry.value == "1")
        claudeOwnedSettings.own
      && builtins.any
        (entry: entry.path == [ "env" "CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC" ] && entry.value == "1")
        (claudeOwnedSettings.own ++ claudeOwnedSettings.default)
    );
    lib.hm.dag.entryAfter [ "writeBoundary" ] ''
      ${claudeSettingsOwnership.command}/bin/claude-settings-ownership ${lib.escapeShellArg homeDir}
    '';

  # alwaysLoad skips tool-search deferral, so Claude uses them over Bash rg.
  # Registered via `claude mcp` (~/.claude.json holds other CLI state).
  # No env here: the patched defaults live in pkgs/drafts-mcp-server.nix.
  home.activation.claudeMcp = lib.hm.dag.entryAfter [ "writeBoundary" ] ''
    claudeBin="${pkgs.claude-code}/bin/claude"
    jqBin="${pkgs.jq}/bin/jq"
    target="${homeDir}/.claude.json"

    registerMcp() {
      name="$1"
      spec="$2"
      current=""
      if [ -f "$target" ]; then
        current=$("$jqBin" -c --arg n "$name" '
          if (.mcpServers[$n] != null) then
            .mcpServers[$n] | {
              command: (.command // ""),
              args: (.args // []),
              env: (.env // {}),
              alwaysLoad: (.alwaysLoad // false)
            }
          else
            empty
          end
        ' "$target" 2>/dev/null || true)
      fi
      wanted=$(printf '%s' "$spec" | "$jqBin" -c '{
        command: (.command // ""),
        args: (.args // []),
        env: (.env // {}),
        alwaysLoad: (.alwaysLoad // false)
      }')

      if [ "$current" = "$wanted" ]; then
        :
      elif [ -n "''${DRY_RUN:-}" ]; then
        echo "claude-mcp: would (re)register $name -> $wanted (was: ''${current:-none})" >&2
      else
        "$claudeBin" mcp remove -s user "$name" >/dev/null 2>&1 || true
        if "$claudeBin" mcp add-json -s user "$name" "$spec" >&2; then
          echo "claude-mcp: registered $name" >&2
        else
          echo "claude-mcp: failed to register $name (see above)" >&2
        fi
      fi
    }

    if [ ! -x "$claudeBin" ]; then
      echo "claude-mcp: claude CLI not found, skipping" >&2
    else
      registerMcp fff '{"type":"stdio","command":"${pkgs.martin.fff-mcp}/bin/fff-mcp","args":[],"alwaysLoad":true}'
      for staleMcp in deepwiki codegraff drafts codedb vesalius; do
        if [ -f "$target" ] && "$jqBin" -e --arg n "$staleMcp" '.mcpServers[$n] != null' "$target" >/dev/null 2>&1; then
          if [ -n "''${DRY_RUN:-}" ]; then
            echo "claude-mcp: would remove $staleMcp" >&2
          else
            "$claudeBin" mcp remove -s user "$staleMcp" >/dev/null 2>&1 || true
          fi
        fi
      done
    fi
  '';
}
