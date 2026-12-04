{ lib
, stdenvNoCC
, fetchurl
}:

let
  version = "18.26.0";

  releaseBase = "https://github.com/atuinsh/atuin/releases/download/v${version}";

  sources = {
    aarch64-darwin = {
      target = "aarch64-apple-darwin";
      hash = "sha256-0zlRbtYepVCwv9PFN29U0bM6dqrao6+4SFcguavdHJc=";
    };
    aarch64-linux = {
      target = "aarch64-unknown-linux-musl";
      hash = "sha256-AIaWRIOZImdcWrlTOkqYK8AlbWLWJ/hLVerTXrukuRE=";
    };
    x86_64-linux = {
      target = "x86_64-unknown-linux-musl";
      hash = "sha256-Ol38bI1ifD4hchxo9HBcbFDFebbfXKfIM9IrcqDkHB8=";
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
