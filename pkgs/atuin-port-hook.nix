{ stdenv, atuin }:

stdenv.mkDerivation {
  pname = "atuin-port-hook";
  version = "0.2.0";
  src = ./claude-hooks;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    $CC -O2 -Wall -Wextra -Werror -std=c11 -DATUIN_BIN="\"${atuin}/bin/atuin\"" -o atuin-port-hook atuin-port-hook.c
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm0755 atuin-port-hook $out/bin/atuin-port-hook
    runHook postInstall
  '';

  meta.mainProgram = "atuin-port-hook";
}
