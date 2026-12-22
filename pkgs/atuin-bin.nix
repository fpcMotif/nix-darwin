{ lib
, stdenvNoCC
, fetchurl
}:

let
  version = "18.29.0";

  releaseBase = "https://github.com/atuinsh/atuin/releases/download/v${version}";

  sources = {
    aarch64-darwin = {
      target = "aarch64-apple-darwin";
      hash = "sha256-IpIj6Gp/omXBaOZEoXRSpjxWqq1b7WaC7UfkOqpZX/0=";
    };
    aarch64-linux = {
      target = "aarch64-unknown-linux-musl";
      hash = "sha256-G9aO81s5GI0ARmS1pmIn9/4sc7WZ/fW038oFifzNezw=";
    };
    x86_64-linux = {
      target = "x86_64-unknown-linux-musl";
      hash = "sha256-abGcS07tEdzqQT0bQzZMsLMbZJufyC69FtVbH34D63Q=";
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
