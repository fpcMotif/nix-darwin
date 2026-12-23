{ writeShellApplication
, coreutils
, jq
}:

writeShellApplication {
  name = "gh-repo-facts";
  runtimeInputs = [ coreutils jq ];
  text = builtins.readFile ../modules/home/gh-repo-facts/gh-repo-facts.sh;
  meta.description = "Read GitHub repo facts in one call each and create branches with safe retries";
}
