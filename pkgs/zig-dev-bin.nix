{ lib
, stdenvNoCC
, fetchurl
}:

let
  version = "0.18.0-dev.1385+f20d3fbca";

  sources = {
    "aarch64-darwin" = {
      url = "https://ziglang.org/builds/zig-aarch64-macos-${version}.tar.xz";
      hash = "sha256-ztrcCJUpzYfzxSz6ausnIp+b9ixWdcdBZIfAwqkytO4=";
    };
    "x86_64-darwin" = {
      url = "https://ziglang.org/builds/zig-x86_64-macos-${version}.tar.xz";
      hash = "sha256-JrP1Q+7QJvce+0a5xmntC3wnhir2PlztZQ5LNJ9z8qA=";
    };
    "aarch64-linux" = {
      url = "https://ziglang.org/builds/zig-aarch64-linux-${version}.tar.xz";
      hash = "sha256-Ivy4p26SvDmltOYNNrPkqkakwlcWGshau5OuCP8F968=";
    };
    "x86_64-linux" = {
      url = "https://ziglang.org/builds/zig-x86_64-linux-${version}.tar.xz";
      hash = "sha256-DzCcxCCewj0n2ldVoYfXfu6InDw46rnz4wki1x5JTDQ=";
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
