{ lib
, stdenvNoCC
, fetchurl
}:

let
  version = "28.0.0-nightly20261229d96d70a642";

  sources = {
    "aarch64-darwin" = {
      url = "https://nodejs.org/download/nightly/v${version}/node-v${version}-darwin-arm64.tar.xz";
      hash = "sha256-RR9kpDeXgxz/urofX0HdT9XInpZ83vSnDoulEJpjGWg=";
    };
  };

  system = stdenvNoCC.hostPlatform.system;
  source = sources.${system} or (throw "node-nightly-bin: unsupported system ${system}");
in
stdenvNoCC.mkDerivation {
  pname = "node-nightly-bin";
  inherit version;

  src = fetchurl { inherit (source) url hash; };

  dontStrip = true;

  installPhase = ''
    runHook preInstall
    install -Dm755 bin/node "$out/bin/node"
    runHook postInstall
  '';

  meta = {
    description = "Node.js prebuilt nightly channel binary";
    homepage = "https://nodejs.org/";
    license = lib.licenses.mit;
    platforms = [ "aarch64-darwin" ];
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
    mainProgram = "node";
  };
}
