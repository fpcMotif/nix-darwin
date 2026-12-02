{ lib
, stdenvNoCC
, fetchurl
}:

let
  version = "18.25.1";

  releaseBase = "https://github.com/atuinsh/atuin/releases/download/v${version}";

  sources = {
    aarch64-darwin = {
      target = "aarch64-apple-darwin";
      hash = "sha256-wtlK502lXGRN4Izj7tsKvV9KMjQPPpuOLa3il2SsUkw=";
    };
    aarch64-linux = {
      target = "aarch64-unknown-linux-musl";
      hash = "sha256-p2r/kVvkCPFeygM9+9VVu40SN+g7CVYvdIFjb3iUVV8=";
    };
    x86_64-linux = {
      target = "x86_64-unknown-linux-musl";
      hash = "sha256-8ryXWI1aqR9JuZIphUThN3bfBEy0uvYGh1x8yEROngA=";
    };
  };

  source = sources.${stdenvNoCC.hostPlatform.system}
    or (throw "atuin-bin is not packaged for ${stdenvNoCC.hostPlatform.system}");
in
stdenvNoCC.mkDerivation {
  pname = "atuin-bin";
  inherit version;

  src = fetchurl {
    url = "${releaseBase}/atuin-${source.target}.tar.gz";
    inherit (source) hash;
  };

  sourceRoot = "atuin-${source.target}";
  dontStrip = true;

  installPhase = ''
    runHook preInstall
    install -Dm0755 atuin "$out/bin/atuin"
    runHook postInstall
  '';

  meta = {
    description = "Shell history and agent threads in SQLite, prebuilt release";
    homepage = "https://atuin.sh";
    changelog = "https://github.com/atuinsh/atuin/releases/tag/v${version}";
    license = lib.licenses.mit;
    mainProgram = "atuin";
    platforms = builtins.attrNames sources;
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
  };
}
