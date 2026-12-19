{ lib
, stdenvNoCC
, fetchurl
}:

let
  version = "3.1.0";

  releaseBase = "https://github.com/jdx/arbitre/releases/download/v${version}";

  sources = {
    aarch64-darwin = {
      target = "darwin_arm64";
      hash = "sha256-kwRZ2Y4wBsXR2zdYlxl18IDS5JYAQVpIyFbZXwI/UuQ=";
    };
    aarch64-linux = {
      target = "linux_arm64";
      hash = "sha256-4K2qSRxAWR5iIMJ8MFEkvPnd6NDI39kmSWWpLnuJMVY=";
    };
    x86_64-linux = {
      target = "linux_amd64";
      hash = "sha256-FY/GI2baNM80YeK2BspkAmxiu8HIWy5Ll9MaZO2aE+k=";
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
