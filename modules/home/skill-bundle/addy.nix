{ lib, pkgs, inputs }:

let
  skillsRoot = inputs.addy-agent-skills + "/skills";

  # Remove the span from `start` up to `stop`, keeping `stop`. Both markers must
  # appear exactly once, so an upstream rename fails the build instead of
  # silently leaving the span in place.
  cutSpan = id: body: { start, stop }:
    let
      head = lib.splitString start body;
      rest = lib.concatStringsSep start (lib.drop 1 head);
      tail = lib.splitString stop rest;
    in
    assert lib.assertMsg (builtins.length head == 2) "addy skill ${id}: cut marker ${start} is not unique";
    assert lib.assertMsg (builtins.length tail >= 2) "addy skill ${id}: cut marker ${stop} missing after ${start}";
    builtins.head head + stop + lib.concatStringsSep stop (lib.drop 1 tail);

  mkSlimAddySkill = { id, description, from ? [ ], to ? [ ], cuts ? [ ], exclude ? [ ], extraInstall ? "" }:
    let
      raw = builtins.readFile (skillsRoot + "/${id}/SKILL.md");
      parts = lib.splitString "\n---\n" raw;
      fm = builtins.head parts;
      originalBody = lib.concatStringsSep "\n---\n" (lib.drop 1 parts);
      fmLines = lib.splitString "\n" fm;
      folded = builtins.foldl'
        (acc: line:
          if lib.hasPrefix "description:" line then
            { found = true; skipping = true; lines = acc.lines ++ [ "description: ${builtins.toJSON description}" ]; }
          else if acc.skipping && (line == "" || lib.hasPrefix " " line || lib.hasPrefix "\t" line) then
            acc
          else
            { inherit (acc) found; skipping = false; lines = acc.lines ++ [ line ]; })
        { found = false; skipping = false; lines = [ ]; }
        fmLines;
      rewrittenFm = lib.concatStringsSep "\n" folded.lines;
      body = lib.replaceStrings from to (builtins.foldl' (cutSpan id) originalBody cuts);
      skillText = rewrittenFm + "\n---\n" + body;
      excludeCheck = lib.concatMapStringsSep " && " (x: ''[ "$fname" != "${x}" ]'') ([ "SKILL.md" ] ++ exclude);
    in
    assert lib.assertMsg (builtins.length parts >= 2 && lib.hasPrefix "---\n" raw) "addy skill ${id} missing YAML frontmatter";
    assert lib.assertMsg folded.found "addy skill ${id} missing description frontmatter";
    assert lib.assertMsg (builtins.stringLength description <= 90) "addy skill ${id} description exceeds 90 chars";
    assert lib.assertMsg (rewrittenFm != fm) "addy skill ${id} description unchanged";
    assert lib.assertMsg (lib.all (s: lib.hasInfix s originalBody) from) "addy skill ${id} SKILL.md drifted upstream";
    pkgs.runCommandLocal "addy-skill-${id}" { } ''
      mkdir -p "$out"
      for f in ${skillsRoot}/${id}/*; do
        fname="$(basename "$f")"
        if ${excludeCheck}; then
          ln -s "$f" "$out/$fname"
        fi
      done
      cp ${pkgs.writeText "SKILL.md" skillText} "$out/SKILL.md"
      chmod 0444 "$out/SKILL.md"
      ${extraInstall}
    '';

  # Every tier-1 addy skill ends with a Common Rationalizations table and a Red
  # Flags list that restate the body; the Verification list covers both, so it
  # stays. Local, not upstream: the trailers are the author's house style.
  trailerCut = { start = "## Common Rationalizations\n"; stop = "## Verification\n"; };

  constraintDrv = mkSlimAddySkill {
    id = "constraint-driven-development";
    description = "Record quality standards in CONSTRAINTS.md and block weakened checks or skipped tests.";
    cuts = [ trailerCut ];
    from = [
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
      "| VERIFY | `/test` |"
      "| REVIEW | `/review` |"
      "| SHIP | `/ship` |"
    ];
    to = [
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
      "| VERIFY | local test run |"
      "| REVIEW | the `code-review` skill |"
      "| SHIP | CI |"
    ];
  };

  securityDrv = mkSlimAddySkill {
    id = "security-and-hardening";
    description = "Harden auth, untrusted input, sessions, secrets, and dependencies against OWASP Top 10.";
    # The Review Checklist section is only the "walk this before sign-off"
    # framing; its reference file is kept, named from the Verification list that
    # follows, which is genuine completion criteria.
    cuts = [{ start = "## Review Checklist\n"; stop = "## Verification\n"; }];
    from = [
      ''### Ask First (Requires Human Approval)

- Adding new authentication flows or changing auth logic
- Storing new categories of sensitive data (PII, payment info)
- Adding new external service integrations
- Changing CORS configuration
- Adding file upload handlers
- Modifying rate limiting or throttling
- Granting elevated permissions or roles''
      "`debugging-and-error-recovery` skill"
      ''## Verification

After implementing security-relevant code:''
    ];
    to = [
      ''### Ask First (Requires Human Approval)

- Adding new authentication flows or changing production auth logic
- Storing new categories of sensitive data (PII, payment info)
- Adding external service integrations with production credentials
- Weakening production CORS, rate limiting, or access-control boundaries
- Granting elevated permissions or roles''
      "`diagnosing-bugs` skill"
      ''## Verification

After implementing security-relevant code. The per-area tables and OWASP quick reference in `references/shared/security-checklist.md` back each item up:''
    ];
  };

  observabilityDrv = mkSlimAddySkill {
    id = "observability-and-instrumentation";
    description = "Add structured logging, metrics, tracing, and alerts so production bugs are diagnosable.";
    cuts = [ trailerCut ];
    from = [ "`debugging-and-error-recovery` skill" ];
    to = [ "`diagnosing-bugs` skill" ];
  };

  deprecationDrv = mkSlimAddySkill {
    id = "deprecation-and-migration";
    description = "Plan deprecations, expand-contract schema migrations, and zero-downtime cutovers.";
    cuts = [ trailerCut ];
    from = [
      "**Status:** Deprecated as of 2025-03-01"
      "`npx migrate-check`"
      "Treat each phase as a thin vertical slice — see the `incremental-implementation` skill."
    ];
    to = [
      "**Status:** Deprecated as of YYYY-MM-DD"
      "`bunx migrate-check`"
      "Treat each phase as a thin vertical slice."
    ];
  };

  a11yScriptOriginal = builtins.readFile (skillsRoot + "/accessibility-engineering/scripts/audit-a11y.sh");
  a11yScriptText =
    let
      rewritten = lib.replaceStrings [ "Requires: npx" "npx --yes" ] [ "Requires: bunx" "bunx" ] a11yScriptOriginal;
    in
    assert lib.assertMsg (rewritten != a11yScriptOriginal) "addy skill accessibility-engineering audit-a11y.sh drifted upstream";
    rewritten;

  a11yDrv = mkSlimAddySkill {
    id = "accessibility-engineering";
    description = "Audit UIs for WCAG 2.2 AA compliance, screen readers, contrast, and axe/pa11y issues.";
    from = [ "npx --yes" ];
    to = [ "bunx" ];
    exclude = [ "scripts" ];
    extraInstall = ''
      mkdir -p "$out/scripts"
      cp ${pkgs.writeText "audit-a11y.sh" a11yScriptText} "$out/scripts/audit-a11y.sh"
      chmod 0555 "$out/scripts/audit-a11y.sh"
    '';
  };

  tier1Drvs = {
    security-and-hardening = securityDrv;
    observability-and-instrumentation = observabilityDrv;
    deprecation-and-migration = deprecationDrv;
    constraint-driven-development = constraintDrv;
  };

  packWebDrvs = {
    api-and-interface-design = mkSlimAddySkill {
      id = "api-and-interface-design";
      description = "Design stable REST, GraphQL, and module type contracts across service boundaries.";
    };
    accessibility-engineering = a11yDrv;
    performance-optimization = mkSlimAddySkill {
      id = "performance-optimization";
      description = "Profile and fix frontend Core Web Vitals, slow queries, N+1 patterns, and bottlenecks.";
    };
    shipping-and-launch = mkSlimAddySkill {
      id = "shipping-and-launch";
      description = "Run pre-launch checklists, monitoring setup, staged rollouts, and rollback plans.";
    };
    ci-cd-and-automation = mkSlimAddySkill {
      id = "ci-cd-and-automation";
      description = "Automate CI/CD build, test, quality gate, and deployment pipeline workflows.";
    };
  };
in
{
  inherit tier1Drvs packWebDrvs;
}
