{ lib, pkgs, inputs }:

let
  skillsRoot = inputs.addy-agent-skills + "/skills";

  constraintSkillText = lib.replaceStrings
    [
      ''description: Establishes a project's quality bar as a written contract and stops agents quietly lowering it. Interviews the user on which dimensions matter, supplies sane default thresholds when they have no number in mind, records everything in CONSTRAINTS.md, and watches the diff for a weakened bar — new @ts-ignore or eslint-disable suppressions, skipped or deleted tests, assertions stripped out, unimplemented stubs, thresholds edited down. Use when no quality bar is written down, when the user says "set up constraints" or "define our standards", when the user wants dimensions they care about — accessibility, web performance, coverage — set up as enforced constraints, when an agent keeps silencing checks or skipping tests to get to green, when you need a coverage or performance threshold and don't know what number to pick, or when an agent writes more code than anyone will read.''
      "tsc --noEmit"
      "eslint ."
      "pip install mypy"
      "pip install pytest-cov"
      "npm i -D"
      "npm run"
    ]
    [
      ''description: Establishes a project's quality bar in CONSTRAINTS.md and blocks weakened checks, skipped tests, or lowered thresholds. Use when setting standards or auditing diff integrity.''
      "bun check -b"
      "bun lint --type-aware"
      "uv add --dev mypy"
      "uv add --dev pytest-cov"
      "bun add -d"
      "bun run"
    ]
    (builtins.readFile (skillsRoot + "/constraint-driven-development/SKILL.md"));

  constraintDrv = pkgs.runCommandLocal "addy-skill-constraint-driven-development" { } ''
    mkdir -p "$out"
    for f in ${skillsRoot}/constraint-driven-development/*; do
      fname="$(basename "$f")"
      if [ "$fname" != "SKILL.md" ]; then
        ln -s "$f" "$out/$fname"
      fi
    done
    cp ${pkgs.writeText "SKILL.md" constraintSkillText} "$out/SKILL.md"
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
    security-and-hardening = skillsRoot + "/security-and-hardening";
    observability-and-instrumentation = skillsRoot + "/observability-and-instrumentation";
    deprecation-and-migration = skillsRoot + "/deprecation-and-migration";
    constraint-driven-development = constraintDrv;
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
