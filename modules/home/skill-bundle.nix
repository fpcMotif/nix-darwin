{ inputs, lib, pkgs, config, ... }:

let
  curation = import ./claude/skill-curation.nix;
  mattpocock = import ./skill-bundle/mattpocock.nix { inherit lib inputs; };
  addy = import ./skill-bundle/addy.nix { inherit lib pkgs inputs; };
  inherit (config.martin.agentSurface.bundleSkills) includeClaude;

  mattpocockRows = map
    (bucket: {
      name = "mp-${bucket}";
      input = "mattpocock-skills";
      subdir = "skills/${bucket}";
    })
    curation.mattpocockBuckets;

  sourceRows = [
    {
      name = "dotfiles-pi";
      input = "dotfiles";
      subdir = "dot_pi/agent/skills";
      nameRegex = "^web-browser$";
    }
    { name = "impeccable"; input = "impeccable"; subdir = ".agents/skills"; }
    # Effect-TS skills: defined but not enabled globally. Effect repos get them
    # per project via templates/effect-skills/devshell.flake.nix.
    { name = "effect-ts"; input = "effect-ts-skills"; subdir = "skills"; }
  ] ++ mattpocockRows;

  rowSource = row: {
    inherit (row) input subdir;
    filter = { maxDepth = 1; }
      // lib.optionalAttrs (row ? nameRegex) { inherit (row) nameRegex; };
  };

  inherit (mattpocock) enabledIds;

  passthroughBundleIds = [ "grill-with-docs" "improve-codebase-architecture" ];
  rewrittenIds = lib.optionals includeClaude
    (lib.subtractLists passthroughBundleIds enabledIds);

  bundleAudience = if includeClaude then "pickers" else "pickers-outside-claude";

  rewrittenDrv = id:
    let
      src = inputs.mattpocock-skills + "/skills/${mattpocock.bucketsById.${id}}/${id}";
      rewrittenText = mattpocock.rewrite id (builtins.readFile (src + "/SKILL.md"));
    in
    pkgs.runCommandLocal "mattpocock-skill-${id}"
      { passthru.hasDisableModelInvocation = lib.hasInfix "disable-model-invocation:" rewrittenText; }
      ''
        mkdir -p "$out"
        shopt -s nullglob
        for f in ${src}/*; do
          fname="$(basename "$f")"
          if [ "$fname" != "SKILL.md" ]; then
            ln -s "$f" "$out/$fname"
          fi
        done
        cp ${pkgs.writeText "SKILL.md" rewrittenText} "$out/SKILL.md"
        chmod 0444 "$out/SKILL.md"
      '';

  mkSlimSkill = { drvName, src, frontmatter, from ? [ ], to ? [ ] }:
    let
      raw = builtins.readFile (src + "/SKILL.md");
      parts = lib.splitString "\n---\n" raw;
      originalBody = lib.concatStringsSep "\n---\n" (lib.drop 1 parts);
      body = lib.replaceStrings from to originalBody;
      skillText = frontmatter + body;
      skillFile = pkgs.writeText "SKILL.md" skillText;
    in
    assert lib.assertMsg (builtins.length parts >= 2 && lib.hasPrefix "---\n" raw) "${drvName}: missing YAML frontmatter";
    assert lib.assertMsg (lib.all (s: lib.hasInfix s originalBody) from) "${drvName}: body drifted upstream";
    assert lib.assertMsg (skillText != raw) "${drvName}: SKILL.md unchanged";
    pkgs.runCommandLocal drvName
      { passthru.hasDisableModelInvocation = lib.hasInfix "disable-model-invocation:" frontmatter; }
      ''
        mkdir -p "$out"
        shopt -s nullglob
        for f in ${src}/*; do
          fname="$(basename "$f")"
          if [ "$fname" != "SKILL.md" ]; then
            ln -s "$f" "$out/$fname"
          fi
        done
        cp ${skillFile} "$out/SKILL.md"
        chmod 0444 "$out/SKILL.md"
      '';

  webBrowserDrv = mkSlimSkill {
    drvName = "web-browser-slim";
    src = inputs.dotfiles + "/dot_pi/agent/skills/web-browser";
    frontmatter = ''
      ---
      name: web-browser
      description: "CDP browser automation for live UI testing, screenshots, and DOM inspection."
      ---
    '';
  };

  impeccableDrv = mkSlimSkill {
    drvName = "impeccable-slim";
    src = inputs.impeccable + "/.agents/skills/impeccable";
    frontmatter = ''
      ---
      name: impeccable
      description: "Design, audit, polish, or animate frontend UI and design tokens."
      metadata:
        version: 4.13.1
      ---
    '';
  };

  perfDrv = mkSlimSkill {
    drvName = "perf-slim";
    src = inputs.auto-optimize + "/skills/auto-optimize-code";
    frontmatter = ''
      ---
      name: perf
      disable-model-invocation: true
      description: "Autonomous benchmark-driven optimization loop (/perf)."
      ---
    '';
    from = [
      "the prompt cache\nlives five, and the turn after a longer call writes the whole context to it\nagain, at many times the price of reading it."
      "\n# auto-optimize-code\n"
      "Developed at the [Programmable Genomics Laboratory](https://programmable-genomics.github.io) @ UMass Chan Medical School.\n\n"
      "MUST, MUST NOT, SHOULD, SHOULD NOT and MAY are as in RFC 2119.\n\n"
      "**REQUIRED first:** "
      "MUST NOT"
      "MUST"
    ];
    to = [
      "long foreground calls risk expiring the active prompt cache and rewriting the full context."
      "\n# perf\n"
      ""
      ""
      "First: "
      "must not"
      "must"
    ];
  };

  # `link` points every target at the same store SKILL.md files. Pi de-dupes
  # skills by realpath, so the shared store paths collapse across picker dirs.
  linkTarget = name: dest: {
    enable = name != "claude" || includeClaude;
    inherit dest;
    structure = "link";
    systems = [ ];
  };
in
{
  imports = [ inputs.agent-skills.homeManagerModules.default ];

  options.martin.agentSurface.bundleSkills = {
    includeClaude = lib.mkOption {
      type = lib.types.bool;
      default = true;
      internal = true;
      description = "Whether the shared bundle also links into ~/.claude/skills when no Claude plugin provides it.";
    };
    pluginProvidedIds = lib.mkOption {
      type = lib.types.listOf lib.types.str;
      readOnly = true;
      internal = true;
      description = "Bundle skill ids that the mattpocock Claude plugin also ships.";
    };
  };

  config = {
    martin.agentSurface.skills = {
      web-browser = {
        source = webBrowserDrv;
        audience = "pickers-outside-claude";
      };
      impeccable = {
        source = impeccableDrv;
        audience = "pickers-outside-claude";
      };
      perf = {
        source = perfDrv;
        audience = "pickers";
      };
    }
    // lib.mapAttrs (_: source: { inherit source; audience = "pickers"; }) addy.tier1Drvs
    // lib.mapAttrs (_: source: { inherit source; audience = "pack-web"; }) addy.packWebDrvs
    // lib.genAttrs rewrittenIds (id: { source = rewrittenDrv id; audience = bundleAudience; });

    martin.agentSurface.bundleSkills = {
      ids = enabledIds;
      audience = bundleAudience;
      pluginProvidedIds = enabledIds;
    };

    programs.agent-skills = {
      enable = true;

      sources = lib.listToAttrs (map (row: lib.nameValuePair row.name (rowSource row)) sourceRows);

      skills = {
        enable = lib.subtractLists rewrittenIds enabledIds;
        enableAll = [ ];
        explicit = { };
      };

      targets = lib.mapAttrs linkTarget config.martin.agentSurface.skillPlacement.pickerDirs;

      # Module default (`[ "/.system" ]`); an empty list would let a future
      # `structure = "symlink-tree"` target rsync --delete over Codex's own
      # `.system` dir. Every target is `link` today, so this is a latent guard.
      excludePatterns = [ "/.system" ];
    };
  };
}
