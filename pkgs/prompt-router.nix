{ stdenv, curl }:

stdenv.mkDerivation {
  pname = "prompt-router";
  version = "0.2.0";
  src = ./claude-hooks;

  buildInputs = [ curl ];

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    $CC -O2 -Wall -Wextra -Werror -std=c11 -o prompt-router prompt-router.c -lcurl -lm
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm0755 prompt-router $out/bin/prompt-router
    runHook postInstall
  '';

  meta.mainProgram = "prompt-router";
}
