{ lib
, stdenvNoCC
, fetchurl
, makeWrapper
, binutils-unwrapped
}:

let
  version = "0.14.4";

  releaseBase = "https://github.com/vercel-labs/zerolang/releases/download/v${version}";

  sources = {
    aarch64-darwin = {
      asset = "zero-darwin-arm64";
      hash = "sha256-VypbmXOZzt44QDjriIMNNk19rtBOHyBW/9jxrXmU3f8=";
    };
    x86_64-darwin = {
      asset = "zero-darwin-x64";
      hash = "sha256-83xyWFoylgKa++Vu4u4UeBRj1DmUE2If672zr0RQMPs=";
    };
    aarch64-linux = {
      asset = "zero-linux-musl-arm64";
      hash = "sha256-QECFxrJ4z7muY7O9DMxrW1P2Z+wuTZjOcbuEyxkoZgo=";
    };
    x86_64-linux = {
      asset = "zero-linux-musl-x64";
      hash = "sha256-htF0gJFyzVT4CNADYmvMStrfiBjM3ddAg4FjFvtDOuQ=";
    };
  };

  system = stdenvNoCC.hostPlatform.system;

  source = sources.${system}
    or (throw "zerolang-bin is not packaged for ${system}");

  guestExec = fetchurl {
    url = "${releaseBase}/guest-exec-linux-x64";
    hash = "sha256-5FfUIpyzkv/An0XqofziQDzx1W8ayULLwSC7iRW9I3E=";
  };
in
stdenvNoCC.mkDerivation {
  pname = "zerolang-bin";
  inherit version;

  src = fetchurl {
    url = "${releaseBase}/${source.asset}";
    inherit (source) hash;
  };

  dontUnpack = true;
  dontStrip = true;

  nativeBuildInputs = [ makeWrapper ];

  installPhase = ''
    runHook preInstall
    install -Dm0755 "$src" "$out/bin/zero"
  '' + lib.optionalString (system == "x86_64-linux") ''
    install -Dm0755 ${guestExec} "$out/bin/guest-exec"
  '' + ''
    wrapProgram "$out/bin/zero" \
      --set-default ZEROLANG_ORACLE_OBJDUMP ${lib.getExe' binutils-unwrapped "objdump"}
    runHook postInstall
  '';

  meta = {
    description = "zerolang project tool and evaluator for hex machine-code programs, prebuilt release";
    homepage = "https://zerolang.ai";
    changelog = "https://github.com/vercel-labs/zerolang/releases/tag/v${version}";
    license = lib.licenses.asl20;
    mainProgram = "zero";
    platforms = builtins.attrNames sources;
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
  };
}
