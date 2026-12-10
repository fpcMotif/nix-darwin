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

  mkSlimSkill = drvName: src: frontmatter:
    let
      raw = builtins.readFile (src + "/SKILL.md");
      body = lib.concatStringsSep "\n---\n" (lib.drop 1 (lib.splitString "\n---\n" raw));
      skillFile = pkgs.writeText "SKILL.md" (frontmatter + body);
    in
    pkgs.runCommandLocal drvName { passthru.hasDisableModelInvocation = lib.hasInfix "disable-model-invocation:" frontmatter; } ''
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

  webBrowserDrv = mkSlimSkill "web-browser-slim" (inputs.dotfiles + "/dot_pi/agent/skills/web-browser") ''
    ---
    name: web-browser
    description: "CDP browser automation for live UI testing, screenshots, and DOM inspection."
    ---
  '';

  autoOptimizeDrv = mkSlimSkill "auto-optimize-code-slim" (inputs.auto-optimize + "/skills/auto-optimize-code") ''
    ---
    name: auto-optimize-code
    disable-model-invocation: true
    description: "Autonomous benchmark-driven optimization loop (/auto-optimize-code)."
    ---
  '';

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
        audience = "pickers";
      };
      impeccable = {
        source = inputs.impeccable + "/.agents/skills/impeccable";
        audience = "pickers-outside-claude";
      };
      auto-optimize-code = {
        source = autoOptimizeDrv;
        audience = "pickers";
      };
    }
    // lib.mapAttrs (_: source: { inherit source; audience = "pickers"; }) addy.tier1Drvs
    // lib.mapAttrs (_: source: { inherit source; audience = "pack-web"; }) addy.packWebDrvs;

    martin.agentSurface.bundleSkills = {
      ids = enabledIds;
      audience = if includeClaude then "pickers" else "pickers-outside-claude";
      pluginProvidedIds = enabledIds;
    };

    programs.agent-skills = {
      enable = true;

      sources = lib.listToAttrs (map (row: lib.nameValuePair row.name (rowSource row)) sourceRows);

      skills = {
        enable = enabledIds;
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
