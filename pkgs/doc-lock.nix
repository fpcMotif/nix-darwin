{ writeShellApplication
, writeText
, ast-grep
, coreutils
, findutils
, git
, jq
, tree-sitter-grammars
}:

let
  sgconfig = writeText "doc-lock-sgconfig.yml" ''
    customLanguages:
      zig:
        libraryPath: ${tree-sitter-grammars.tree-sitter-zig}/parser
        extensions: [zig]
  '';
in
writeShellApplication {
  name = "doc-lock";
  runtimeInputs = [ ast-grep coreutils findutils git jq ];
  runtimeEnv.DOC_LOCK_SGCONFIG = sgconfig;
  excludeShellChecks = [ "SC2016" ];
  text = builtins.readFile ../modules/home/doc-lock/doc-lock.sh;
}
