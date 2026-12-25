{ stdenv }:

stdenv.mkDerivation {
  pname = "claude-hooks";
  version = "0.1.0";
  src = ./claude-hooks;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    $CC -O2 -Wall -Wextra -Werror -std=c11 -o claude-hooks hooks.c
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm0755 claude-hooks $out/bin/claude-hooks
    for name in pre-bash shell-guard search-guard pr-body-guard browser-file-guard context-handoff shell-routing agent-guard agy-guard read-guard repl-cap repl-guard task-sweep statusline; do
      ln -s claude-hooks "$out/bin/$name"
    done
    runHook postInstall
  '';

  meta.mainProgram = "claude-hooks";
}
