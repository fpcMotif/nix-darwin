{ lib
, stdenvNoCC
, fetchurl
}:

let
  version = "0.18.0-dev.1936+475c4cee8";

  sources = {
    "aarch64-darwin" = {
      url = "https://ziglang.org/builds/zig-aarch64-macos-${version}.tar.xz";
      hash = "sha256-pbmTwmphjPoH/0QSw+jvt37QTEnfemAdOdx9/jP9F9U=";
    };
    "x86_64-darwin" = {
      url = "https://ziglang.org/builds/zig-x86_64-macos-${version}.tar.xz";
      hash = "sha256-Cg4Iicp+mViFYV+nCQtke+U1TA1trMEKfDqUHfiG0x8=";
    };
    "aarch64-linux" = {
      url = "https://ziglang.org/builds/zig-aarch64-linux-${version}.tar.xz";
      hash = "sha256-9/kCzWhzhBhRtqTJAAiS1vareWIl/MmCnPTlvuDEGVs=";
    };
    "x86_64-linux" = {
      url = "https://ziglang.org/builds/zig-x86_64-linux-${version}.tar.xz";
      hash = "sha256-Fa2OBwNsZ8TGTGr7FJcFcOMRPAT9JU5iu3g3YQJFXfk=";
    };
  };

  system = stdenvNoCC.hostPlatform.system;
  source = sources.${system} or (throw "zig-dev-bin: unsupported system ${system}");
in
stdenvNoCC.mkDerivation {
  pname = "zig";
  inherit version;

  src = fetchurl { inherit (source) url hash; };

  dontStrip = true;

  installPhase = ''
    runHook preInstall
    mkdir -p "$out/bin" "$out/lib/zig"
    cp -r * "$out/lib/zig/"
    ln -s "$out/lib/zig/zig" "$out/bin/zig"
    runHook postInstall
  '';

  meta = {
    description = "General-purpose programming language and toolchain for maintaining robust, optimal, and reusable software (development master build)";
    homepage = "https://ziglang.org/";
    license = lib.licenses.mit;
    platforms = builtins.attrNames sources;
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
    mainProgram = "zig";
  };
}
