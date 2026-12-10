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

  rewrittenIds = lib.optionals includeClaude
    (builtins.filter (id: builtins.elem id enabledIds) (builtins.attrNames mattpocock.rewrites));

  bundleAudience = if includeClaude then "pickers" else "pickers-outside-claude";

  rewrittenDrv = id:
    let
      src = inputs.mattpocock-skills + "/skills/${mattpocock.rewrites.${id}.bucket}/${id}";
      rewrittenText = mattpocock.rewrite id (builtins.readFile (src + "/SKILL.md"));
    in
    pkgs.runCommandLocal "mattpocock-skill-${id}" { } ''
      mkdir -p "$out"
      for f in ${src}/*; do
        fname="$(basename "$f")"
        if [ "$fname" != "SKILL.md" ]; then
          ln -s "$f" "$out/$fname"
        fi
      done
      cp ${pkgs.writeText "SKILL.md" rewrittenText} "$out/SKILL.md"
      chmod 0444 "$out/SKILL.md"
    '';

  autoOptimizeSrc = inputs.auto-optimize + "/skills/auto-optimize-code";
  autoOptimizeOriginal = builtins.readFile (autoOptimizeSrc + "/SKILL.md");
  autoOptimizeText =
    let
      rewritten = lib.replaceStrings
        [
          ''description: >-
  Search for a faster, leaner or smaller implementation of code by running
  many small experiments and keeping what survives. Use when asked to
  optimize, speed up or slim a function, a script, a command-line tool or a
  library, or to search over implementations of it for speed, memory or output
  size; to improve one number while another must not move ("faster, but
  outputs match to 1e-5"); to check on a running search or read what one
  found ("how is the search going", "what is on the frontier", "what did A7
  try"); to end, resume or finish one; or to ship the winner ("ship it",
  "open a PR with the result", "apply the change to my script"): written
  into the original files, as a branch, or as an optimization PR, a
  unit-test PR and a bug report on GitHub, reviewed before posting. Covers
  the objective/gate/observer interview, a git worktree per iteration,
  optimizing a copy of a GitHub repository, new unit tests as a gate, a setup
  subagent for the benchmark and baseline, median-of-N-seeds against a noise
  band, a tree search that promotes each kept change, generated briefs and
  READMEs, the paired timing of the winner, shipping, the final report, and
  the dashboard. Router skill: read the step's reference file under `references/`
  before doing that step's work.''
          "the prompt cache\nlives five, and the turn after a longer call writes the whole context to it\nagain, at many times the price of reading it."
        ]
        [
          ''description: Search for a faster or smaller code implementation via benchmarked tree-search iterations and ship the winner.
disable-model-invocation: true''
          "long foreground calls risk expiring the active prompt cache and rewriting the full context."
        ]
        autoOptimizeOriginal;
    in
    assert lib.assertMsg (rewritten != autoOptimizeOriginal) "auto-optimize-code SKILL.md drifted upstream";
    rewritten;
  autoOptimizeDrv = pkgs.runCommandLocal "auto-optimize-code-skill" { } ''
    mkdir -p "$out"
    for f in ${autoOptimizeSrc}/*; do
      fname="$(basename "$f")"
      if [ "$fname" != "SKILL.md" ]; then
        ln -s "$f" "$out/$fname"
      fi
    done
    cp ${pkgs.writeText "SKILL.md" autoOptimizeText} "$out/SKILL.md"
    chmod 0444 "$out/SKILL.md"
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
        source = inputs.dotfiles + "/dot_pi/agent/skills/web-browser";
        audience = "pickers-outside-claude";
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
