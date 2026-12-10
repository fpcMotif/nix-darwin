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
    "claude-opus-5"
    "claude-fable-5"
    "claude-sonnet-5"
    "claude-haiku-4-5"
    "playbooks/prototype.md"
    "**deslop**"
    "**no-comments**"
    "**technical-writing**"
    "**unslop**"
    "**in-your-own-words**"
    "unslop rule"
    "leaf SKILL.md"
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
    "the **web-browser** skill"
    "**writing-for-agents**"
    "**pstack-principles**"
    "per the Docs lock in CLAUDE.md"
    "## Names used in the playbooks"
    "## Nix install"
    "`fable` is Fable 5.1"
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
helpers.testSuite "pstack-hygiene" [
  (helpers.assertTest "pstack-hygiene-ids-exist"
    (lib.all (id: builtins.pathExists (root + "/${id}/SKILL.md")) installedIds)
    "a selected pstack id no longer exists upstream; update pstackSkills in modules/home/claude/pstack.nix")

  (helpers.assertTest "pstack-hygiene-no-residue"
    (residueHits == [ ])
    "a plugin-only or upstream spelling survived the transform, so an upstream reword moved an anchor: ${lib.concatStringsSep ", " residueHits}")

  (helpers.assertTest "pstack-hygiene-rewrites-present"
    (missing == [ ])
    "an expected rewrite is missing from poteto-mode: ${lib.concatStringsSep " | " missing}")

  (helpers.assertTest "pstack-hygiene-principles-complete"
    (sectionCount == builtins.length principleDirs)
    "pstack-principles has ${toString sectionCount} sections but upstream ships ${toString (builtins.length principleDirs)} principle-* leaves")

  (helpers.assertTest "pstack-hygiene-principles-anchors"
    (!(has principlesSkill "../principle-"))
    "a sibling link in a principle leaf was not turned into a section anchor")

  (helpers.assertTest "pstack-hygiene-agent-pointer"
    (has agent "description: Subagent for poteto-mode playbook steps" && has agent "pstack-principles")
    "poteto-agent.md was not rewritten; upstream changed its description or body")

  (helpers.assertTest "pstack-hygiene-role-sheet"
    (builtins.length sheetLines == 15)
    "pstack-models.md has ${toString (builtins.length sheetLines)} role lines, expected 15")

  (helpers.assertTest "pstack-hygiene-principles-typescript"
    (!(has principlesSkill "**typescript-best-practices**"))
    "pstack-principles still mentions **typescript-best-practices**")

  (helpers.assertTest "pstack-hygiene-slash-only-frontmatter"
    (lib.all (id: has (built id) "disable-model-invocation: true") [ "arena" "swarm" "interrogate" "architect" "figure-it-out" ]
      && !(has poteto "disable-model-invocation: true"))
    "slash-only pstack skills must set disable-model-invocation: true while poteto-mode stays model-invoked")
]
