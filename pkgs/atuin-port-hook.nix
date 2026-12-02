{ writeShellApplication
, coreutils
, jq
, atuin
}:

writeShellApplication {
  name = "atuin-port-hook";
  runtimeInputs = [ coreutils jq atuin ];
  text = builtins.readFile ./atuin-port-hook.sh;
}
