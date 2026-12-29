{ inputs, pkgs, lib, self, ... }:

let
  helpers = import ../lib/assertions.nix { inherit pkgs; };

  pstack = import (self + "/modules/home/claude/pstack.nix") { inherit lib pkgs inputs; };

  root = inputs.pstack-claude + "/plugins/pstack/skills";
  built = id: pstack.pstackTransform id {
    original = builtins.readFile (root + "/${id}/SKILL.md");
    dependencies = "";
  };
  has = text: needle: lib.hasInfix needle text;

  # RESTATED: the ids claude.nix installs from pstack.
  installedIds = [
    "poteto-mode"
    "how"
    "why"
    "architect"
    "arena"
    "swarm"
    "interrogate"
    "figure-it-out"
    "benchmark-checklist"
    "blast-radius"
    "correct"
    "reflect"
    "show-me-your-work"
    "create-verification-skill"
    "maintain-verification-skill"
  ];

  # Spellings that must never reach an installed SKILL.md. The alias section
  # poteto-mode carries names foreign spellings on purpose, as lookup keys,
  # so the scan covers the text above it.
  residue = [
    "pstack:"
    "plugin-dev:"
    "/setup-pstack"
    "lists its path per runtime"
    "read the [platform mapping]"
    "claude-opus-5"
    "claude-fable-5"
    "claude-sonnet-5"
    "claude-haiku-4-5"
    "opus-6"
    "sonnet-6"
    "playbooks/prototype.md"
    "**deslop**"
    "**no-comments**"
    "**technical-writing**"
    "**unslop**"
    "**in-your-own-words**"
    "unslop rule"
    "leaf SKILL.md"
    "principle skill"
    "<plugin>"
    "readonly: true"
    "CLAUDE_CODE_ENABLE_TODO_TOOLS"
    "—"
  ];
  aboveAliases = text: builtins.head (lib.splitString "## Names used in the playbooks" text);
  residueHits = lib.concatMap
    (id: let text = aboveAliases (built id); in map (r: "${id}: ${r}") (builtins.filter (r: has text r) residue))
    installedIds;

  # Rewrites poteto-mode must carry after the transform.
  poteto = built "poteto-mode";
  expected = [
    "subagent_type: \"poteto-agent\""
    "the **prototype** skill (`/prototype`)"
    "**diagnosing-bugs**"
    "the **tdd** skill (`/tdd`)"
    "the **simplify** skill (`/simplify`)"
    "the Writing section of CLAUDE.md"
    "the **browser-checks** skill"
    "**writing-for-agents**"
    "**pstack-principles**"
    "per the Docs lock in CLAUDE.md"
    "## Names used in the playbooks"
    "## Nix install"
    "takes only the aliases `fable`, `opus`, `sonnet`, and `haiku`"
    "the Final report section of CLAUDE.md"
  ];
  missing = builtins.filter (e: !(has poteto e)) expected;

  principleDirs = builtins.filter (lib.hasPrefix "principle-") (builtins.attrNames (builtins.readDir root));
  principlesSkill = pstack.pstackPrinciplesSkill;
  sectionCount = builtins.length
    (builtins.filter (l: lib.hasPrefix "## principle-" l) (lib.splitString "\n" principlesSkill));

  agent = pstack.pstackAgentText "poteto-agent.md";

  roleLine = l: builtins.match "[a-z ,-]+: (opus|fable|sonnet|haiku)(, (opus|fable|sonnet|haiku))*" l != null;
  sheetLines = builtins.filter roleLine (lib.splitString "\n" pstack.pstackModelsSheetText);
in
helpers.testSuite "pstack-drift" [
  (helpers.assertTest "pstack-drift-ids-exist"
    (lib.all (id: builtins.pathExists (root + "/${id}/SKILL.md")) installedIds)
    "a selected pstack id no longer exists upstream; update pstackSkills in modules/home/claude/pstack.nix")

  (helpers.assertTest "pstack-drift-no-residue"
    (residueHits == [ ])
    "a plugin-only or upstream spelling survived the transform, so an upstream reword moved an anchor: ${lib.concatStringsSep ", " residueHits}")

  (helpers.assertTest "pstack-drift-rewrites-present"
    (missing == [ ])
    "an expected rewrite is missing from poteto-mode: ${lib.concatStringsSep " | " missing}")

  (helpers.assertTest "pstack-drift-principles-complete"
    (sectionCount == builtins.length principleDirs)
    "pstack-principles has ${toString sectionCount} sections but upstream ships ${toString (builtins.length principleDirs)} principle-* leaves")

  (helpers.assertTest "pstack-drift-principles-anchors"
    (!(has principlesSkill "../principle-"))
    "a sibling link in a principle leaf was not turned into a section anchor")

  (helpers.assertTest "pstack-drift-principles-descriptions"
    (has principlesSkill "Bias toward deletion and the smallest change that solves the problem.")
    "pstack-principles dropped leaf YAML descriptions")

  (helpers.assertTest "pstack-drift-agent-pointer"
    (has agent "description: Subagent for poteto-mode playbook steps"
      && has agent "Spawn a fresh poteto-agent per task"
      && has agent "pstack-principles")
    "poteto-agent.md was not rewritten; upstream changed its description or body")

  (helpers.assertTest "pstack-drift-role-sheet"
    (builtins.length sheetLines == 10)
    "pstack-models.md has ${toString (builtins.length sheetLines)} role lines, expected 10")

  (helpers.assertTest "pstack-drift-principles-typescript"
    (!(has principlesSkill "**typescript-best-practices**"))
    "pstack-principles still mentions **typescript-best-practices**")

  (helpers.assertTest "pstack-drift-slash-only-frontmatter"
    (lib.all
      (id: has (built id) "disable-model-invocation: true"
        && (pstack.pstackDrvs.${id}.passthru.hasDisableModelInvocation or false))
      pstack.pstackSlashOnlyIds
    && !(has poteto "disable-model-invocation: true")
    && !(pstack.pstackDrvs.poteto-mode.passthru.hasDisableModelInvocation or false))
    "slash-only pstack skills must set disable-model-invocation: true and passthru while poteto-mode stays model-invoked")

  (helpers.assertTest "pstack-drift-descriptions-slim"
    (lib.all
      (id: builtins.hasAttr id pstack.pstackDescriptions
        && builtins.stringLength pstack.pstackDescriptions.${id} <= 95)
      pstack.pstackSkills)
    "every pstack skill description must stay <= 95 chars")

  (helpers.assertTest "pstack-drift-agy-tools"
    (
      let agyTools = pstack.pstackAgyToolsText; in
      has agyTools "bgrep -n PAT DIR"
      && has agyTools "ax URL"
      && has agyTools "agent-checkout create-many"
      && !(has agyTools "`rg`")
      && !(has agyTools "`rg --files`")
      && !(has agyTools "`curl`")
      && !(has agyTools "`git worktree add`")
    )
    "poteto-mode/references/agy-tools.md must rewrite rg, curl, and git worktree add to guard-safe equivalents")
]
