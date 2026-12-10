{ lib, pkgs, inputs }:

let
  skillsRoot = inputs.addy-agent-skills + "/skills";

  mkPatchedSkill = id: from: to:
    let
      original = builtins.readFile (skillsRoot + "/${id}/SKILL.md");
      rewritten = lib.replaceStrings from to original;
    in
    assert lib.assertMsg (rewritten != original) "addy skill ${id} SKILL.md drifted upstream";
    pkgs.runCommandLocal "addy-skill-${id}" { } ''
      mkdir -p "$out"
      for f in ${skillsRoot}/${id}/*; do
        fname="$(basename "$f")"
        if [ "$fname" != "SKILL.md" ]; then
          ln -s "$f" "$out/$fname"
        fi
      done
      cp ${pkgs.writeText "SKILL.md" rewritten} "$out/SKILL.md"
      chmod 0444 "$out/SKILL.md"
    '';

  constraintDrv = mkPatchedSkill "constraint-driven-development"
    [
      ''description: Establishes a project's quality bar as a written contract and stops agents quietly lowering it. Interviews the user on which dimensions matter, supplies sane default thresholds when they have no number in mind, records everything in CONSTRAINTS.md, and watches the diff for a weakened bar — new @ts-ignore or eslint-disable suppressions, skipped or deleted tests, assertions stripped out, unimplemented stubs, thresholds edited down. Use when no quality bar is written down, when the user says "set up constraints" or "define our standards", when the user wants dimensions they care about — accessibility, web performance, coverage — set up as enforced constraints, when an agent keeps silencing checks or skipping tests to get to green, when you need a coverage or performance threshold and don't know what number to pick, or when an agent writes more code than anyone will read.''
      "An `npm run check`"
      "pipx install semgrep"
      "code-review-and-quality"
      "test-driven-development"
      "interview-me"
      "`/build auto`"
      "| BUILD | `/build` |"
      "Last reviewed: 2026-08-08 by @addy"
      "tsc --noEmit"
      "eslint ."
      "pip install mypy"
      "pip install pytest-cov"
      "npm i -D"
      "npm run"
    ]
    [
      ''description: Establishes a project's quality bar in CONSTRAINTS.md and blocks weakened checks, skipped tests, or lowered thresholds. Use when setting standards or auditing diff integrity.''
      "A `bun run check`"
      "uv tool install semgrep"
      "code-review"
      "tdd"
      "grilling"
      "an autonomous build loop"
      "| BUILD | local pre-commit / CI |"
      "Last reviewed: YYYY-MM-DD by @owner"
      "bun check -b"
      "bun lint --type-aware"
      "uv add --dev mypy"
      "uv add --dev pytest-cov"
      "bun add -d"
      "bun run"
    ];

  securityDrv = mkPatchedSkill "security-and-hardening"
    [
      ''description: Hardens code against vulnerabilities. Use when auditing an input handler for vulnerabilities, when handling user input, authentication, data storage, or external integrations, or when checking a login flow is safe against the OWASP Top Ten. Use when building any feature that accepts untrusted data, manages user sessions or session cookies, or interacts with third-party services. Use when auditing dependencies for known vulnerabilities, triaging package-manager audit findings, or assessing supply-chain risk in a new package. Use when personal data or privacy compliance (GDPR, CCPA) is involved.''
      ''### Ask First (Requires Human Approval)

- Adding new authentication flows or changing auth logic
- Storing new categories of sensitive data (PII, payment info)
- Adding new external service integrations
- Changing CORS configuration
- Adding file upload handlers
- Modifying rate limiting or throttling
- Granting elevated permissions or roles''
    ]
    [
      ''description: Hardens code against vulnerabilities (input validation, auth, sessions, OWASP Top Ten, dependency audit, privacy).''
      ''### Ask First (Requires Human Approval)

- Adding new authentication flows or changing production auth logic
- Storing new categories of sensitive data (PII, payment info)
- Adding external service integrations with production credentials
- Weakening production CORS, rate limiting, or access-control boundaries
- Granting elevated permissions or roles''
    ];

  observabilityDrv = mkPatchedSkill "observability-and-instrumentation"
    [
      ''description: Instruments code so production behavior is visible and diagnosable. Use when adding logging, metrics, tracing, or alerting. Use when shipping any feature that runs in production and you need evidence it works. Use when production issues are reported but you can't tell what happened from the available data.''
    ]
    [
      ''description: Instruments production code with structured logging, metrics, tracing, and alerting so failures are diagnosable.''
    ];

  deprecationDrv = mkPatchedSkill "deprecation-and-migration"
    [
      ''description: Manages deprecation and migration. Use when removing old systems, APIs, or features. Use when migrating users from one implementation to another. Use when migrating a database schema in production, such as renaming or dropping a column without downtime (expand/contract). Use when deciding whether to maintain or sunset existing code.''
      "**Status:** Deprecated as of 2025-03-01"
      "`npx migrate-check`"
    ]
    [
      ''description: Plans deprecations, zero-downtime schema migrations (expand/contract), and API or system cutovers without breaking callers.''
      "**Status:** Deprecated as of YYYY-MM-DD"
      "`bunx migrate-check`"
    ];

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
    security-and-hardening = securityDrv;
    observability-and-instrumentation = observabilityDrv;
    deprecation-and-migration = deprecationDrv;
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
