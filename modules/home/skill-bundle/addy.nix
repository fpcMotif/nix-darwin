{ lib, pkgs, inputs }:

let
  skillsRoot = inputs.addy-agent-skills + "/skills";

  mkSlimAddySkill = { id, description, from ? [ ], to ? [ ] }:
    let
      raw = builtins.readFile (skillsRoot + "/${id}/SKILL.md");
      parts = lib.splitString "\n---\n" raw;
      fmLines = lib.splitString "\n" (builtins.head parts);
      rewrittenFm = (builtins.foldl'
        (acc: line:
          if lib.hasPrefix "description:" line then
            { skipping = true; lines = acc.lines ++ [ ''description: "${description}"'' ]; }
          else if acc.skipping && (line == "" || lib.hasPrefix " " line || lib.hasPrefix "\t" line) then
            acc
          else
            { skipping = false; lines = acc.lines ++ [ line ]; })
        { skipping = false; lines = [ ]; }
        fmLines).lines;
      body = lib.replaceStrings from to (lib.concatStringsSep "\n---\n" (lib.drop 1 parts));
      skillText = lib.concatStringsSep "\n" rewrittenFm + "\n---\n" + body;
    in
    pkgs.runCommandLocal "addy-skill-${id}" { } ''
      mkdir -p "$out"
      for f in ${skillsRoot}/${id}/*; do
        fname="$(basename "$f")"
        if [ "$fname" != "SKILL.md" ]; then
          ln -s "$f" "$out/$fname"
        fi
      done
      cp ${pkgs.writeText "SKILL.md" skillText} "$out/SKILL.md"
      chmod 0444 "$out/SKILL.md"
    '';

  a11ySkillText = lib.replaceStrings
    [ "npx --yes" ]
    [ "bunx" ]
    (builtins.readFile (skillsRoot + "/accessibility-engineering/SKILL.md"));

  a11yScriptText = lib.replaceStrings
    [ "Requires: npx" "npx --yes" ]
    [ "Requires: bunx" "bunx" ]
    (builtins.readFile (skillsRoot + "/accessibility-engineering/scripts/audit-a11y.sh"));

  a11yDrv = pkgs.runCommandLocal "addy-skill-accessibility-engineering" { } ''
    mkdir -p "$out/scripts"
    for f in ${skillsRoot}/accessibility-engineering/*; do
      fname="$(basename "$f")"
      if [ "$fname" != "SKILL.md" ] && [ "$fname" != "scripts" ]; then
        ln -s "$f" "$out/$fname"
      fi
    done
    cp ${pkgs.writeText "SKILL.md" a11ySkillText} "$out/SKILL.md"
    chmod 0444 "$out/SKILL.md"
    cp ${pkgs.writeText "audit-a11y.sh" a11yScriptText} "$out/scripts/audit-a11y.sh"
    chmod 0555 "$out/scripts/audit-a11y.sh"
  '';

  tier1Drvs = {
    security-and-hardening = mkSlimAddySkill {
      id = "security-and-hardening";
      description = "Harden auth, untrusted input, sessions, secrets, and dependencies against OWASP risks.";
    };
    observability-and-instrumentation = mkSlimAddySkill {
      id = "observability-and-instrumentation";
      description = "Add structured logging, metrics, tracing, and health signals so production behavior is diagnosable.";
    };
    deprecation-and-migration = mkSlimAddySkill {
      id = "deprecation-and-migration";
      description = "Plan zero-downtime API, feature, and expand-contract schema migrations and deprecations.";
    };
    constraint-driven-development = mkSlimAddySkill {
      id = "constraint-driven-development";
      description = "Record quality thresholds in CONSTRAINTS.md and block weakened checks or skipped tests.";
      from = [ "tsc --noEmit" "eslint ." "pip install mypy" "pip install pytest-cov" "npm i -D" "npm run" ];
      to = [ "bun check -b" "bun lint --type-aware" "uv add --dev mypy" "uv add --dev pytest-cov" "bun add -d" "bun run" ];
    };
  };

  packWebDrvs = {
    api-and-interface-design = skillsRoot + "/api-and-interface-design";
    accessibility-engineering = a11yDrv;
    performance-optimization = skillsRoot + "/performance-optimization";
    shipping-and-launch = skillsRoot + "/shipping-and-launch";
    ci-cd-and-automation = skillsRoot + "/ci-cd-and-automation";
  };
in
{
  inherit tier1Drvs packWebDrvs;
}
