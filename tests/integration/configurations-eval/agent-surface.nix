ctx:

let
  inherit (ctx) helpers lib darwinConfig darwinHome user guideCatalog;
  inherit (import ../../../modules/home/claude/skill-curation.nix) handInstalledPluginSkillIds;
in
[
  (helpers.assertTest "darwin-atel-adapters"
    (darwinConfig.environment.etc ? "codex/requirements.toml"
      && lib.hasInfix "atel-codex-hook" darwinConfig.environment.etc."codex/requirements.toml".text
      && lib.any (p: lib.getName p == "atel") darwinHome.home.packages
      && darwinHome.home.file ? ".pi/agent/extensions/atel-auto.ts"
      && darwinHome.home.file ? ".omp/agent/extensions/atel-auto.ts")
    "host f should wire atel into packages, Pi, OMP, and Codex requirements.toml")

  (helpers.assertTest "darwin-doc-lock-adapters"
    (darwinConfig.environment.etc ? "codex/requirements.toml"
      && darwinHome.xdg.configFile ? "hk/config.pkl"
      && darwinHome.home.file ? ".claude/hooks/doc-lock"
      && lib.hasInfix "## Docs lock" darwinHome.home.file.".claude/CLAUDE.md".source.text)
    "host f should wire doc-lock into Codex, hk, Claude hooks, and the agent guides")

  (helpers.assertTest "darwin-codex-shell-guards"
    (
      let reqs = darwinConfig.environment.etc."codex/requirements.toml".text;
      in lib.hasInfix "pre-bash --codex" reqs
        && lib.hasInfix "shell-routing --codex" reqs
        && lib.hasInfix "[[hooks.SessionStart]]" reqs
        && lib.hasInfix "[[hooks.SubagentStart]]" reqs
    )
    "host f should wire pre-bash and shell-routing into Codex requirements.toml")

  (helpers.assertTest "darwin-cleanup-covers-every-skill-target"
    (
      let
        targetDirs = lib.attrValues darwinHome.martin.agentSurface.skillTargetDirs;
        purgeLine = lib.findFirst (lib.hasInfix "for skills_rel in ") ""
          (lib.splitString "\n" darwinHome.home.activation.cleanupLegacyDotfiles.data);
        purgedDirs = lib.splitString " " (lib.removeSuffix "; do" (lib.trim purgeLine));
      in
      lib.all (dir: builtins.elem dir purgedDirs) targetDirs
      && builtins.elem ".gemini/config/skills" targetDirs
    )
    "cleanupLegacyDotfiles should sweep every skill picker dir from the Agent surface catalog, .gemini/config/skills included")

  (helpers.assertTest "darwin-skill-visibility-states"
    (
      let visibility = darwinHome.martin.agentSurface.skillPlacement.visibility or { };
      in (visibility.codex.qa or null) == "off"
        && (visibility.codex.request-refactor-plan or null) == "off"
        && (visibility.codex.show-me or null) == "on"
        && (visibility.claude.show-me or null) == "on"
        && (visibility.omp.jj or null) == "on"
        && (visibility.claude.varlock-setup or null) == "absent"
        && lib.all
        (harness: lib.all (id: (visibility.${harness}.${id} or "absent") == "off")
          darwinHome.martin.agentSurface.skillsOff.${harness})
        (lib.attrNames darwinHome.martin.agentSurface.skillsOff)
    )
    "Skill visibility should give each harness on, off, or absent: Codex turns qa off, omp sees jj through ~/.agents/skills, and Claude cannot see the outside-claude varlock-setup")

  (helpers.assertTest "darwin-codex-skill-off-entries"
    (
      let
        codexToml = darwinConfig.environment.etc."codex/config.toml".text;
        offEntry = path: lib.hasInfix "path = \"/Users/${user}/${path}/SKILL.md\"\nenabled = false" codexToml;
      in
      lib.all offEntry [
        ".agents/skills/qa"
        ".codex/skills/qa"
        ".agents/skills/request-refactor-plan"
        ".codex/skills/request-refactor-plan"
        ".agents/skills/review"
      ]
      && !(lib.hasInfix "migrate-to-shoehorn" codexToml)
      && !(lib.hasInfix ".codex/skills/review/" codexToml)
    )
    "the Codex config should disable each Codex off skill in every folder Codex reads that holds it, and nothing that is not installed")

  (helpers.assertTest "darwin-claude-hidden-matches-visibility"
    (
      let
        manifest = builtins.fromJSON darwinHome.home.file.".config/agent-skills/manifest.json".source.text;
        claudeOff = lib.attrNames (lib.filterAttrs (_: state: state == "off")
          (darwinHome.martin.agentSurface.skillPlacement.visibility.claude or { }));
      in
      lib.sort lib.lessThan (lib.unique manifest.claudeHidden) == lib.sort lib.lessThan claudeOff
    )
    "Claude's hidden list should be exactly the skills Skill visibility marks off for Claude")

  (helpers.assertTest "darwin-skill-bundle-no-mattpocock-transform"
    (
      let
        inherit (darwinHome.martin.agentSurface.bundleSkills) includeClaude pluginProvidedIds;
        explicit = darwinHome.programs.agent-skills.skills.explicit;
      in
      includeClaude || lib.all
        (id: !(builtins.elem id pluginProvidedIds) && !(lib.hasPrefix "mp-" explicit.${id}.from))
        (builtins.attrNames explicit)
    )
    "with the mattpocock plugin on, a mattpocock skill became an explicit skill, the only place a Nix `transform` can attach; forks shadow the plugin copy and list the skill twice")

  (helpers.assertTest "darwin-skill-bundle-no-in-progress-source"
    (!(darwinHome.programs.agent-skills.sources ? mp-in-progress))
    "the mp-in-progress source was re-added; teach lives in productivity/ now, so its regex matches nothing and risks a duplicate-id throw")

  (helpers.assertTest "darwin-skill-bundle-dedup-is-claude-only"
    (
      let
        inherit (darwinHome.martin.agentSurface) bundleSkills skillPlacement;
        inherit (bundleSkills) includeClaude pluginProvidedIds;
        expectedClaudeState = if includeClaude then "on" else "absent";
      in
      pluginProvidedIds != [ ]
      && lib.all
        (id:
          builtins.elem id bundleSkills.ids
          && (skillPlacement.visibility.claude.${id} or null) == expectedClaudeState
          && (skillPlacement.visibility.codex.${id} or null) == "on")
        pluginProvidedIds
      && (skillPlacement.visibility.claude.poteto-mode or null) == "on"
      && (skillPlacement.visibility.codex.poteto-mode or null) == "on"
    )
    "shared bundle and pstack skills reach both Claude Code and non-Claude pickers directly under Nix ownership")

  (helpers.assertTest "darwin-guide-pointers-resolve"
    (
      let
        placement = darwinHome.martin.agentSurface.skillPlacement;
        manifest = builtins.fromJSON darwinHome.home.file.".config/agent-skills/manifest.json".source.text;
        installed = lib.attrNames darwinHome.home.file;
        userOwned = [ "devv" "nix-config" ".codex/config.toml" ".claude/plugins" ];
        readers = {
          claude = "claude";
          codex = "codex";
          omp = "omp";
          antigravity = "antigravity";
          general = null;
        };
        matches = regex: text: lib.concatMap (m: if builtins.isList m then [ (builtins.head m) ] else [ ]) (builtins.split regex text);
        under = prefix: path: path == prefix || lib.hasPrefix "${prefix}/" path;
        fileResolves = pointer:
          let path = lib.removeSuffix "/" (lib.removePrefix "~/" (lib.removeSuffix "." pointer));
          in lib.any (key: under key path || under path key) installed || lib.any (owned: under owned path) userOwned;
        skillResolves = harness: id:
          if harness == null then builtins.elem id (placement.idsByHost.agents or [ ])
          else (placement.visibility.${harness}.${id} or "absent") == "on"
            || (harness == "claude" && builtins.elem id ((manifest.pluginOmitted or manifest.pluginProvided) ++ handInstalledPluginSkillIds));
        failures = lib.concatLists (lib.mapAttrsToList
          (name: harness:
            let
              host = guideCatalog.hosts.${name};
              linkedFromStartup = guide: !(builtins.elem guide host.extras)
                || lib.hasInfix "~/${guide.target}" host.startup.content;
              text = lib.concatMapStrings (guide: guide.content) (builtins.filter linkedFromStartup host.guides);
            in
            map (p: "${name}: ${p}") (builtins.filter (p: !(fileResolves p)) (matches "(~/[A-Za-z0-9._/-]+)" text))
            ++ map (id: "${name}: `${id}` skill") (builtins.filter (id: !(skillResolves harness id)) (matches "`([a-z0-9-]+)` skill" text))
            ++ map (p: "${name}: ${p}") (matches "(/Users/[A-Za-z0-9._/-]+)" text))
          readers);
      in
      lib.warnIf (failures != [ ]) "unresolved guide pointers: ${lib.concatStringsSep ", " failures}" (failures == [ ])
    )
    "every skill and file a guide points to should be reachable by the harness that reads the guide")

  (helpers.assertTest "darwin-review-host-is-code-review"
    (
      builtins.elem "code-review" darwinHome.martin.agentSurface.bundleSkills.ids
      && !(builtins.elem "review" darwinHome.martin.agentSurface.bundleSkills.ids)
    )
    "code-review must remain the sole bundle review host skill")

  (helpers.assertTest "darwin-code-dev-skill-catalog"
    (
      let
        visibility = darwinHome.martin.agentSurface.skillPlacement.visibility;
        tier1 = [
          "security-and-hardening"
          "observability-and-instrumentation"
          "deprecation-and-migration"
          "constraint-driven-development"
        ];
        retired = [
          "ubiquitous-language"
          "design-an-interface"
          "claude-handoff"
          "implement"
          "implement-spec"
          "handoff"
        ];
      in
      lib.all (id: (visibility.claude.${id} or null) == "on" && (visibility.codex.${id} or null) == "on") tier1
      && lib.all (id: (visibility.claude.${id} or "absent") == "absent" && (visibility.codex.${id} or "absent") == "absent") retired
    )
    "Global catalog must expose Tier-1 code-dev skills and omit retired duplicates")

  (helpers.assertTest "darwin-eli5-claude-only-generative-ui"
    (
      let
        visibility = darwinHome.martin.agentSurface.skillPlacement.visibility;
      in
      (visibility.claude.eli5 or null) == "on"
      && (visibility.antigravity.eli5 or null) == "on"
      && !(darwinHome.home.file ? ".claude/skills/generative-ui")
      && darwinHome.home.file.".claude/skills/eli5".source.name == "agent-skill-eli5-claude"
      && darwinHome.home.file.".gemini/config/skills/eli5".source.name == "agent-skill-eli5-standard"
    )
    "eli5 should reach Claude with its Claude-only generative-ui overlay, leave Antigravity on the standard copy, and never expose generative-ui globally in Claude")

  (helpers.assertTest "darwin-claude-only-slash-derivations"
    (
      darwinHome.home.file.".claude/skills/swarm".source.name == "pstack-skill-swarm"
      && darwinHome.home.file.".gemini/config/skills/swarm".source.name == "agent-skill-swarm-standard"
      && (darwinHome.home.file.".claude/skills/perf".source.passthru.hasDisableModelInvocation or false)
      && darwinHome.home.file.".gemini/config/skills/perf".source.name == "agent-skill-perf-standard"
      && darwinHome.home.file.".claude/skills/clean".source.name == "agent-skill-clean-claude"
      && darwinHome.home.file.".gemini/config/skills/clean".source.name == "agent-skill-clean-standard"
    )
    "slash-only skills must keep their Claude copies and strip disable-model-invocation: true for non-Claude hosts")

  (helpers.assertTest "darwin-fast-orchestration-model-invoked"
    (
      (darwinHome.martin.agentSurface.skillPlacement.visibility.claude.fast-orchestration or null) == "on"
      && !(lib.hasInfix "disable-model-invocation"
        (builtins.readFile "${darwinHome.home.file.".claude/skills/fast-orchestration".source}/SKILL.md"))
    )
    "fast-orchestration must stay model-invoked in Claude Code so agents discover it without slash invocation")
]
