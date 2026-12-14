{ inputs, pkgs, lib, self, ... }:

let
  helpers = import ../lib/assertions.nix { inherit pkgs; };

  curation = import (self + "/modules/home/claude/skill-curation.nix");
  mattpocock = import (self + "/modules/home/skill-bundle/mattpocock.nix") { inherit lib inputs; };
  inherit (mattpocock) upstreamIds;
  upstreamText = id: builtins.readFile
    (inputs.mattpocock-skills + "/skills/${mattpocock.rewrites.${id}.bucket}/${id}/SKILL.md");
  disabled = curation.disabledMattpocockSkills;
  leanExcluded = curation.leanExcludedMattpocockSkills;

  # Restated on purpose: claude.nix derives its list with readDir, so each new
  # directory under modules/home/skills must also be named here.
  vendored = [ "browser-checks" "jj" "setup-ts-deep-modules" ];

  vendoredOnDisk = builtins.attrNames (lib.filterAttrs
    (name: type:
      type == "directory"
      && builtins.pathExists (self + "/modules/home/skills/${name}/SKILL.md"))
    (builtins.readDir (self + "/modules/home/skills")));

  sorted = lib.sort (a: b: a < b);
  userRoot = self + "/modules/home/skills/user";
  projectRoot = self + "/modules/home/skills/project";
  skillHosts = import (self + "/modules/home/skills/hosts.nix");
  pinned = import (self + "/modules/home/skill-bundle/pinned.nix") { inherit inputs lib; };
  placedIds = lib.concatLists (builtins.attrValues (removeAttrs skillHosts [ "hosts" ]))
    ++ builtins.attrNames skillHosts.hosts;
  dirNames = root: builtins.attrNames (lib.filterAttrs (_: type: type == "directory") (builtins.readDir root));
  userDirs = dirNames userRoot;
  projectDirs = dirNames projectRoot;
  overlapDirs = lib.intersectLists userDirs projectDirs;
  allClassifiedDirs = userDirs ++ projectDirs;
  dirPathOf = id: pinned.${id} or (if builtins.elem id userDirs then userRoot + "/${id}" else projectRoot + "/${id}");
in
helpers.testSuite "skill-drift" (
  (map
    (id: helpers.assertTest "skill-drift-rewrite-applies-${id}"
      (lib.hasInfix mattpocock.rewrites.${id}.old (upstreamText id)
      && !(lib.hasInfix mattpocock.rewrites.${id}.old (mattpocock.rewrite id (upstreamText id))))
      "upstream '${id}' no longer contains the sentence its rewrite replaces; update `rewrites` in skill-bundle/mattpocock.nix")
    (builtins.attrNames mattpocock.rewrites))
  ++
  # 1. Every exclusion term must still name a live upstream skill so upstream
  #    renames do not leave silent no-ops in the exclusion lists.
  (map
    (id: helpers.assertTest "skill-drift-exclusion-live-${id}"
      (builtins.elem id upstreamIds)
      "exclusion list names '${id}', which is missing from promoted mattpocock-skills buckets — delete the entry or fix the typo")
    (disabled ++ leanExcluded))

  # 2. A vendored fork must not shadow a promoted upstream skill. Both would
  #    write the same picker path, which is a conflicting-definition eval error
  #    thrown far from its cause.
  ++ (map
    (id: helpers.assertTest "skill-drift-vendored-not-upstream-${id}"
      (!(builtins.elem id upstreamIds))
      "vendored skill '${id}' collides with a promoted upstream bucket id; if upstream promoted it, retire the fork instead")
    vendored)

  ++ [
    (helpers.assertTest "skill-drift-pinned-sources"
      (lib.all (id: !(builtins.elem id allClassifiedDirs))
        (skillHosts.pack-antithesis ++ [ "skill-creator" ]))
      "pinned skills must not have shadow copies in either local skill root")

    (helpers.assertTest "skill-drift-personal-source-complete"
      (placedIds != [ ]
      && overlapDirs == [ ]
      && sorted (allClassifiedDirs ++ builtins.attrNames pinned) == sorted (lib.unique placedIds)
      && lib.all
        (id:
          let dir = dirPathOf id; in
          builtins.pathExists (dir + "/SKILL.md")
          && builtins.readFile (dir + "/SKILL.md") != "")
        placedIds
      && lib.all (hosts: hosts != [ ]) (builtins.attrValues skillHosts.hosts))
      "every user and project skill dir must have a nonempty SKILL.md, appear in skills/hosts.nix, and live in only one scope")

    (helpers.assertTest "skill-drift-prompt-coach-everywhere"
      (builtins.elem "prompt-coach" skillHosts.everywhere)
      "prompt-coach must reach every harness, Claude Code included")
    (helpers.assertTest "skill-drift-eli5-everywhere"
      (builtins.elem "eli5" skillHosts.everywhere)
      "eli5 must reach every harness, Claude Code included")
    (helpers.assertTest "skill-drift-ste80-targets"
      (builtins.elem "ste80" skillHosts.pack-writing)
      "ste80 lives in pack-writing instead of global pickers.")

    (helpers.assertTest "skill-drift-simplify-omits-claude"
      (!(builtins.elem "claude" skillHosts.hosts.simplify))
      "simplify stays off Claude Code so the built-in command is not shadowed")

    (pkgs.runCommandLocal "skill-drift-frontmatter-and-links"
      { nativeBuildInputs = [ pkgs.bash pkgs.gawk pkgs.gnugrep pkgs.coreutils ]; }
      ''
        set -euo pipefail
        check_skill() {
          local dir=$1 id=$2
          local file="$dir/SKILL.md"
          head -n 1 "$file" | grep -qx -- '---' || { echo "$id: missing frontmatter start" >&2; exit 1; }
          local name
          name=$(awk 'NR==1{next} /^---$/{exit} /^name:/{sub(/^name:[[:space:]]*/, ""); print; exit}' "$file" | tr -d "\"'[:space:]")
          [ "$name" = "$id" ] || { echo "$id: frontmatter name '$name' does not match directory '$id'" >&2; exit 1; }
          echo "$name" | grep -Eq '^[a-z0-9]+(-[a-z0-9]+)*$' || { echo "$id: name '$name' is not kebab-case" >&2; exit 1; }
          awk 'NR==1{next} /^---$/{exit} /^description:[[:space:]]*[^[:space:]]/{found=1; exit} END{exit !found}' "$file" \
            || { echo "$id: missing non-empty description" >&2; exit 1; }
        }
        ${lib.concatMapStringsSep "\n" (id: ''check_skill ${lib.escapeShellArg (self + "/modules/home/skills/${id}")} ${lib.escapeShellArg id}'') vendored}
        ${lib.concatMapStringsSep "\n" (id: ''check_skill ${lib.escapeShellArg (dirPathOf id)} ${lib.escapeShellArg id}'') placedIds}
        touch "$out"
      '')

    # 3. claude.nix derives localSkillIds from readDir, so this checks that a
    #    new modules/home/skills/<id> directory is added deliberately.
    (helpers.assertTest "skill-drift-vendored-dirs-match"
      (sorted vendoredOnDisk == sorted vendored)
      "modules/home/skills/ holds ${toString vendoredOnDisk} but this test expects ${toString vendored} — add the new skill here deliberately")
  ]
)
