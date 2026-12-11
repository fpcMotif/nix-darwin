{ lib, inputs }:

let
  curation = import ../claude/skill-curation.nix;

  bucketIds = bucket:
    let root = inputs.mattpocock-skills + "/skills/${bucket}";
    in builtins.attrNames (lib.filterAttrs
      (name: type:
        type == "directory" && builtins.pathExists (root + "/${name}/SKILL.md"))
      (builtins.readDir root));

  upstreamIds = lib.unique (lib.concatMap bucketIds curation.mattpocockBuckets);
  bucketsById = lib.mergeAttrsList
    (map (bucket: lib.genAttrs (bucketIds bucket) (_: bucket)) curation.mattpocockBuckets);
  excludedIds = curation.disabledMattpocockSkills ++ curation.leanExcludedMattpocockSkills;
  enabledIds = builtins.filter (id: !(builtins.elem id excludedIds)) upstreamIds;

  slimDescriptions = {
    code-review = "Review branch/PR changes in parallel for Standards and Spec compliance.";
    codebase-design = "Shared vocabulary for designing deep modules, seams, and testable interfaces.";
    diagnosing-bugs = "Diagnosis loop for hard bugs, failing tests, and performance regressions.";
    domain-modeling = "Build or sharpen a project domain model, GLOSSARY.md, and ADRs.";
    grill-with-docs = "Relentless plan or design interview that records ADRs and glossary entries.";
    improve-codebase-architecture = "Scan a codebase for deepening opportunities, render an HTML report, and grill choices.";
    pr = "Write a PR body.";
    prototype = "Build a throwaway prototype to test a state model, logic, or UI design.";
    research = "Research a topic from primary sources and write findings to a repo Markdown file.";
    retro = "Conduct a retrospective on a coding session to improve the agent environment.";
    setup-matt-pocock-skills = "Configure repo issue tracker, triage labels, and domain doc layout.";
    tdd = "Test-driven development with vertical red-green-refactor slices at seams.";
    to-spec = "Synthesize the current conversation into a spec on the project issue tracker.";
    to-tickets = "Break a plan or spec into tracer-bullet tickets with blocking edges on the tracker.";
    triage = "Triage issues and external PRs, verify reproductions, and write agent briefs.";
    wayfinder = "Map large multi-session work as decision tickets on your tracker and resolve them.";
    grilling = "Grill the user relentlessly about a plan, decision, or design.";
    to-questionnaire = "Turn unresolved decisions into a structured questionnaire for someone else.";
    writing-for-agents = "Author and edit agent skills, AGENTS.md, or CLAUDE.md instructions.";
  };

  rewrites = {
    code-review = {
      bucket = "engineering";
      old = "Under 400 words.";
      new = "Report every finding, in one or two lines each.";
    };
    grilling = {
      bucket = "productivity";
      old = "When a frontier question needs a fact from the environment (filesystem, tools, etc.), dispatch a sub-agent with a fresh context window to find it; don't ask the user for anything you could look up yourself.";
      new = "When a frontier question needs a fact from the environment (filesystem, tools, etc.), look it up directly with your search and file tools (or dispatch a subagent only for large unfamiliar areas); don't ask the user for anything you could look up yourself.";
    };
    wayfinder = {
      bucket = "engineering";
      old = ''If in doubt, call the Skill tool twice, for "grilling" and "domain-modeling".'';
      new = ''If the ticket needs clarification, invoke `grilling` (and `domain-modeling` only if terminology or ADRs are shifting).'';
      more = [
        {
          old = ''Always call the Skill tool twice, for "grilling" and "domain-modeling".'';
          new = ''Call the Skill tool for "grilling", and for "domain-modeling" when terminology or ADRs are shifting.'';
        }
      ];
    };
    to-spec = {
      bucket = "engineering";
      old = "Do NOT interview the user; just synthesize what you already know.";
      new = "Don't interview the user; synthesize what you already know and confirm only the test seams.";
    };
  };

  rewritePairs = id:
    if rewrites ? ${id}
    then [{ inherit (rewrites.${id}) old new; }] ++ (rewrites.${id}.more or [ ])
    else [ ];

  rewrite = id: raw:
    let
      description = slimDescriptions.${id} or (throw "mattpocock slimDescriptions missing '${id}'");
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
      pairs = rewritePairs id;
      body = lib.replaceStrings (map (p: p.old) pairs) (map (p: p.new) pairs) originalBody;
    in
    assert lib.assertMsg (builtins.length parts >= 2 && lib.hasPrefix "---\n" raw) "mattpocock ${id}: missing YAML frontmatter";
    assert lib.assertMsg folded.found "mattpocock ${id}: missing description frontmatter";
    assert lib.assertMsg (builtins.stringLength description <= 90) "mattpocock ${id}: description exceeds 90 chars";
    assert lib.assertMsg (rewrittenFm != fm) "mattpocock ${id}: description unchanged";
    assert lib.assertMsg (lib.all (p: lib.hasInfix p.old originalBody) pairs) "mattpocock ${id}: body rewrite target missing upstream";
    rewrittenFm + "\n---\n" + body;
in
assert lib.assertMsg (lib.all (id: builtins.hasAttr id slimDescriptions && builtins.stringLength slimDescriptions.${id} <= 90) enabledIds)
  "every enabled mattpocock skill must have a <= 90 char slimDescription";
{
  inherit upstreamIds bucketsById slimDescriptions rewrites rewrite enabledIds;
}
