{ lib
, stdenvNoCC
, fetchurl
}:

let
  version = "3.2.0";

  releaseBase = "https://github.com/jdx/arbitre/releases/download/v${version}";

  sources = {
    aarch64-darwin = {
      target = "darwin_arm64";
      hash = "sha256-A1CnOrTuMnaGmdzfPQ2JwJgGF2IwTMaT1a5weniildg=";
    };
    aarch64-linux = {
      target = "linux_arm64";
      hash = "sha256-PiZ0pYi87EcEewpyKxROBxKwT5P2Ka1u5LAjQ1bDeJQ=";
    };
    x86_64-linux = {
      target = "linux_amd64";
      hash = "sha256-Z3P2qobsgNGmE/K14n6TulQQBYHjZJm9/6TfkyXQVfM=";
    };
  };

  source = sources.${stdenvNoCC.hostPlatform.system}
    or (throw "arbitre-bin is not packaged for ${stdenvNoCC.hostPlatform.system}");
in
stdenvNoCC.mkDerivation {
  pname = "arbitre-bin";
  inherit version;

  src = fetchurl {
    url = "${releaseBase}/arbitre_${version}_${source.target}.tar.gz";
    inherit (source) hash;
  };

  sourceRoot = ".";
  dontStrip = true;

  installPhase = ''
    runHook preInstall
    install -Dm0755 arbitre "$out/bin/arbitre"
    runHook postInstall
  '';

  meta = {
    description = "GitHub Actions workflow linter, fixer and local runner, prebuilt release";
    homepage = "https://arbitre.jdx.dev";
    changelog = "https://github.com/jdx/arbitre/releases/tag/v${version}";
    license = lib.licenses.mit;
    mainProgram = "arbitre";
    platforms = builtins.attrNames sources;
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
  };
}
