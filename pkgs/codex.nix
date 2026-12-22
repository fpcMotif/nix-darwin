{ lib
, stdenvNoCC
, fetchurl
, makeWrapper
, ripgrep
, bubblewrap
,
}:

let
  version = "0.180.0-alpha.22";

  sources = {
    aarch64-darwin = {
      asset = "codex-aarch64-apple-darwin";
      hash = "sha256-9Iz8qX+ADupZNmq89PqzfyfYdGL68SI1tizIWCv752c=";
      host.asset = "codex-code-mode-host-aarch64-apple-darwin";
      host.hash = "sha256-R9HhaqhE/xvXFY7erHsgopRzvyu8zTB4cq2WQoOgo2U=";
    };
    x86_64-darwin = {
      asset = "codex-x86_64-apple-darwin";
      hash = "sha256-+fzzos3U0d/RxV9eqi9O5uYufvRqbm/l5gx90UJ8KII=";
      host.asset = "codex-code-mode-host-x86_64-apple-darwin";
      host.hash = "sha256-6j+20YL16RPZdFK8ki6mun5JozB/xOEdWf7xpr4FomM=";
    };
    aarch64-linux = {
      asset = "codex-aarch64-unknown-linux-musl";
      hash = "sha256-7yzBtZlRSGBe1yiJPlCkSrsHPaUgzFYATcIvdJq/pnE=";
      host.asset = "codex-code-mode-host-aarch64-unknown-linux-musl";
      host.hash = "sha256-A8Iq2pJq6mrwKhStZ6hnE4Fl5gOG9nGOCeiF47/I4nQ=";
    };
    x86_64-linux = {
      asset = "codex-x86_64-unknown-linux-musl";
      hash = "sha256-k8WEWM4ucs0NYdb3u+lFwwB8phT6+tE/UbcH9kTeXFU=";
      host.asset = "codex-code-mode-host-x86_64-unknown-linux-musl";
      host.hash = "sha256-S287Izn+EnXswMmndxLzCEsBkbKzbATUF2YzCPv389A=";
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
