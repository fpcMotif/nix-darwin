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
  excludedIds = curation.disabledMattpocockSkills ++ curation.leanExcludedMattpocockSkills;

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
    };
  };
in
{
  inherit upstreamIds rewrites;
  rewrite = id: lib.replaceStrings [ rewrites.${id}.old ] [ rewrites.${id}.new ];
  enabledIds = builtins.filter (id: !(builtins.elem id excludedIds)) upstreamIds;
}
