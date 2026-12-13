{ stdenv
, git
, jujutsu
}:

stdenv.mkDerivation {
  pname = "agent-checkout";
  version = "0.2.0";
  src = ./claude-hooks;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    $CC -O2 -Wall -Wextra -Werror -std=c11 \
      -DGIT_BIN_DIR="\"${git}/bin\"" \
      -DJJ_BIN_DIR="\"${jujutsu}/bin\"" \
      -o agent-checkout agent-checkout.c -lpthread
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm0755 agent-checkout $out/bin/agent-checkout
    runHook postInstall
  '';

  meta.mainProgram = "agent-checkout";
}
