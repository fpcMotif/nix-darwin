{ lib
, stdenv
, makeBinaryWrapper
, git
}:

stdenv.mkDerivation {
  pname = "doc-lock";
  version = "3";
  src = ./claude-hooks;

  dontConfigure = true;

  nativeBuildInputs = [ makeBinaryWrapper ];

  buildPhase = ''
    runHook preBuild
    $CC -O2 -Wall -Wextra -Werror -std=c11 -o doc-lock doc-lock.c
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm0755 doc-lock $out/libexec/doc-lock
    makeWrapper $out/libexec/doc-lock $out/bin/doc-lock \
      --prefix PATH : ${lib.makeBinPath [ git ]}
    runHook postInstall
  '';

  meta = {
    description = "Edit gate that keeps coding agents from changing comments and Markdown outside docs work";
    mainProgram = "doc-lock";
  };
}
