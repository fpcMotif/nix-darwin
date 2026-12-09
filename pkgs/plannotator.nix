{ lib
, stdenv
, fetchurl
, autoPatchelfHook
}:

let
  version = "0.29.18";

  sources = {
    "aarch64-darwin" = {
      url = "https://github.com/backnotprop/plannotator/releases/download/v${version}/plannotator-darwin-arm64";
      hash = "sha256-SUbFRYtw0/PtBqs+XrKXGcF1QrJ+Mu21bZuGvDNGTgY=";
    };
    "x86_64-darwin" = {
      url = "https://github.com/backnotprop/plannotator/releases/download/v${version}/plannotator-darwin-x64";
      hash = "sha256-V+X586DQnOZIm+e666NktXrKxQSkA94A768lcnsNZNA=";
    };
    "aarch64-linux" = {
      url = "https://github.com/backnotprop/plannotator/releases/download/v${version}/plannotator-linux-arm64";
      hash = "sha256-1fOhYvY3Fa0K3+zLiJmwRGu9cT6/SjBiHiH4e1zCm4c=";
    };
    "x86_64-linux" = {
      url = "https://github.com/backnotprop/plannotator/releases/download/v${version}/plannotator-linux-x64";
      hash = "sha256-GoAiHRuQ0O5OIwEHZlZzCeTVPxOjqTNfR9MNFDSzM3U=";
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
