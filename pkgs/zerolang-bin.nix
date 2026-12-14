{ lib
, stdenvNoCC
, fetchurl
, makeWrapper
, binutils-unwrapped
}:

let
  version = "0.10.0";

  releaseBase = "https://github.com/vercel-labs/zerolang/releases/download/v${version}";

  sources = {
    aarch64-darwin = {
      asset = "zero-darwin-arm64";
      hash = "sha256-R2sfyEHsINLW9koRyUBZdVmY2EltWU07biKFDSf3H44=";
    };
    x86_64-darwin = {
      asset = "zero-darwin-x64";
      hash = "sha256-pCBc/8Bz8onvh6e0Bs2AMaHNj6soFAyTehTTQV95nRA=";
    };
    aarch64-linux = {
      asset = "zero-linux-musl-arm64";
      hash = "sha256-jN6JmBYT4nlevf2sft4IWbI90/p+43QZvkioLsmO87o=";
    };
    x86_64-linux = {
      asset = "zero-linux-musl-x64";
      hash = "sha256-f8fWonQdNc3PlCUm30eNWQwaObeTGpiFvlxJ+VzwQCs=";
    };
  };

  system = stdenvNoCC.hostPlatform.system;

  source = sources.${system}
    or (throw "zerolang-bin is not packaged for ${system}");

  guestExec = fetchurl {
    url = "${releaseBase}/guest-exec-linux-x64";
    hash = "sha256-G9SZvtDTJHG/hu8IkA1kAhVuBap35AwV7fW3jXOje0o=";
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
