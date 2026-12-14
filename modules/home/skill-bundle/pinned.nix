{ inputs, lib }:

let
  hosts = import ../skills/hosts.nix;
in
lib.genAttrs hosts.pack-antithesis (id: inputs.antithesis-skills + "/${id}")
  // {
  skill-creator = inputs.anthropic-skills + "/skills/skill-creator";
}
