{ stdenv, curl }:

stdenv.mkDerivation {
  pname = "signpost";
  version = "0.2.0";
  src = ./claude-hooks;

  buildInputs = [ curl ];

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    $CC -O2 -Wall -Wextra -Werror -std=c11 -o signpost signpost.c -lcurl -lm
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm0755 signpost $out/bin/signpost
    runHook postInstall
  '';

  meta.mainProgram = "signpost";
}
