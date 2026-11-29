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
  enabledIn = ids: builtins.filter (id: !(builtins.elem id excludedIds)) ids;
in
{
  inherit upstreamIds;
  enabledIds = enabledIn upstreamIds;
  enabledByBucket = lib.genAttrs curation.mattpocockBuckets (bucket: enabledIn (bucketIds bucket));
}
