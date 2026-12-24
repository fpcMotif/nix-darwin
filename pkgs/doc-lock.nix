{ stdenv
, git
}:

stdenv.mkDerivation {
  pname = "doc-lock";
  version = "3";
  src = ./claude-hooks;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    $CC -O2 -Wall -Wextra -Werror -std=c11 \
      -DGIT_BIN_DIR="\"${git}/bin\"" \
      -o doc-lock doc-lock.c -lpthread
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm0755 doc-lock $out/bin/doc-lock
    runHook postInstall
  '';

  meta = {
    description = "Edit gate that keeps coding agents from changing comments and Markdown outside docs work";
    mainProgram = "doc-lock";
  };
}
