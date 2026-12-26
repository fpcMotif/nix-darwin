{ lib
, stdenvNoCC
, fetchurl
, makeWrapper
, ripgrep
, bubblewrap
,
}:

let
  version = "0.181.0-alpha.22";

  sources = {
    aarch64-darwin = {
      asset = "codex-aarch64-apple-darwin";
      hash = "sha256-/A0rLm1W+4YUBkONuLro3YIrSGVrbGZU6m95ql4q/wA=";
      host.asset = "codex-code-mode-host-aarch64-apple-darwin";
      host.hash = "sha256-eW7NK7OPU1AOfG2sPEutfgQdkfLDcI5bi+LhRaxo4Ys=";
    };
    x86_64-darwin = {
      asset = "codex-x86_64-apple-darwin";
      hash = "sha256-bJBsjp+9glGQGSn6F9fuNI/hWZNb1AglxltFpAD1Law=";
      host.asset = "codex-code-mode-host-x86_64-apple-darwin";
      host.hash = "sha256-p4DuAaX+ItN3QcFy15JqDyNdzuLjOcQrpD0SkyE+EnA=";
    };
    aarch64-linux = {
      asset = "codex-aarch64-unknown-linux-musl";
      hash = "sha256-4mDhdkwhTvtxAV9QZOB7514SEqrsfyKLcw/Cw5zj6LY=";
      host.asset = "codex-code-mode-host-aarch64-unknown-linux-musl";
      host.hash = "sha256-UG3EHzWDt+8AImoCCA0vb8Ey9lOFTjZxFDsOi2C2zU4=";
    };
    x86_64-linux = {
      asset = "codex-x86_64-unknown-linux-musl";
      hash = "sha256-wGvf8bz5Ye2M/H4vOxQGQPa9ljCbrt0hKe7unskXd+Q=";
      host.asset = "codex-code-mode-host-x86_64-unknown-linux-musl";
      host.hash = "sha256-u2AvqbZdWw1E0yvPzQUcRBAlSYQ1RXsGW1ULKQd8JgI=";
    };
  };

  source = sources.${stdenvNoCC.hostPlatform.system}
    or (throw "codex is not packaged for ${stdenvNoCC.hostPlatform.system}");
  release = asset: hash: fetchurl {
    url = "https://github.com/openai/codex/releases/download/rust-v${version}/${asset}.tar.gz";
    inherit hash;
  };
  codeModeHost = release source.host.asset source.host.hash;
in
stdenvNoCC.mkDerivation {
  pname = "codex";
  inherit version;

  src = release source.asset source.hash;

  nativeBuildInputs = [ makeWrapper ];
  dontUnpack = true;

  installPhase = ''
    runHook preInstall

    tar -xzf "$src"
    install -Dm0755 "${source.asset}" "$out/bin/codex"
    tar -xzf "${codeModeHost}"
    install -Dm0755 "${source.host.asset}" "$out/bin/codex-code-mode-host"

    wrapProgram "$out/bin/codex" --prefix PATH : ${
      lib.makeBinPath ([ ripgrep ] ++ lib.optionals stdenvNoCC.hostPlatform.isLinux [ bubblewrap ])
    }

    runHook postInstall
  '';

  meta = {
    description = "Lightweight coding agent that runs in your terminal";
    homepage = "https://github.com/openai/codex";
    changelog = "https://github.com/openai/codex/releases/tag/rust-v${version}";
    license = lib.licenses.asl20;
    mainProgram = "codex";
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
    platforms = builtins.attrNames sources;
  };
}
