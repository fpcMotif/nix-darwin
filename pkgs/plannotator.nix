{ lib
, stdenv
, fetchurl
, autoPatchelfHook
}:

let
  version = "0.29.51";

  sources = {
    "aarch64-darwin" = {
      url = "https://github.com/backnotprop/plannotator/releases/download/v${version}/plannotator-darwin-arm64";
      hash = "sha256-O7PbTVXu8CFt+YtAk0LqcRNIaGKcracNDjG8YKjI2c0=";
    };
    "x86_64-darwin" = {
      url = "https://github.com/backnotprop/plannotator/releases/download/v${version}/plannotator-darwin-x64";
      hash = "sha256-O8yDMLm3t/+YF4rKdPJPSizKBAmEBUCEqPIsCA+PkO4=";
    };
    "aarch64-linux" = {
      url = "https://github.com/backnotprop/plannotator/releases/download/v${version}/plannotator-linux-arm64";
      hash = "sha256-rs45u7ccxsVV06w2RjDc1DCzPWmLXu2OYhnAhHHWdLU=";
    };
    "x86_64-linux" = {
      url = "https://github.com/backnotprop/plannotator/releases/download/v${version}/plannotator-linux-x64";
      hash = "sha256-Z8vduaAI2LnvZGZ2MNUn1IgVT0Wpbt+TZPfHPSZFcVA=";
    };
  };

  source = sources.${stdenv.hostPlatform.system}
    or (throw "plannotator: unsupported platform ${stdenv.hostPlatform.system}");
in
stdenv.mkDerivation {
  pname = "plannotator";
  inherit version;

  src = fetchurl { inherit (source) url hash; };

  nativeBuildInputs = lib.optionals stdenv.hostPlatform.isLinux [ autoPatchelfHook ];

  dontUnpack = true;
  # Stripping cuts the Bun single-file payload appended to the binary.
  dontStrip = true;

  installPhase = ''
    runHook preInstall
    install -Dm0755 "$src" "$out/bin/plannotator"
    runHook postInstall
  '';

  doInstallCheck = true;
  installCheckPhase = ''
    runHook preInstallCheck
    HOME="$TMPDIR"
    [ "$("$out/bin/plannotator" --version)" = "plannotator ${version}" ]
    runHook postInstallCheck
  '';

  meta = {
    description = "Interactive plan and diff review UI for coding agents";
    homepage = "https://plannotator.ai";
    changelog = "https://github.com/backnotprop/plannotator/releases/tag/v${version}";
    license = lib.licenses.asl20;
    mainProgram = "plannotator";
    platforms = builtins.attrNames sources;
    sourceProvenance = with lib.sourceTypes; [ binaryNativeCode ];
  };
}
