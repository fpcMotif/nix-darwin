{ lib
, stdenvNoCC
, fetchurl
, makeWrapper
, ripgrep
, bubblewrap
,
}:

let
  version = "0.176.0-alpha.16";

  sources = {
    aarch64-darwin = {
      asset = "codex-aarch64-apple-darwin";
      hash = "sha256-A6ihjLvq0NXmPQPs0dVjiksv3MmerxY0qK0fh0a29Zs=";
      host.asset = "codex-code-mode-host-aarch64-apple-darwin";
      host.hash = "sha256-k5NL0ct4wID1SOQ8t/n6EXNUW6rfO9Gprx266zgxOZQ=";
    };
    x86_64-darwin = {
      asset = "codex-x86_64-apple-darwin";
      hash = "sha256-eMB6+GnNR+4kvP7kiyeITrvN7QbLmeS5rAyiLvxbZYQ=";
      host.asset = "codex-code-mode-host-x86_64-apple-darwin";
      host.hash = "sha256-nefAbh9HttbFSbuOpbkVpCNTMEQHaeTPUsB19ztDxJo=";
    };
    aarch64-linux = {
      asset = "codex-aarch64-unknown-linux-musl";
      hash = "sha256-hdZ64+rRAzcJtif3cmDi12xZqK9pJ7Zd6KiLlLKbh6E=";
      host.asset = "codex-code-mode-host-aarch64-unknown-linux-musl";
      host.hash = "sha256-sojFmnAa4s2MRz0GrwX51ufLcQdyOkM03xkQ6wmF2jo=";
    };
    x86_64-linux = {
      asset = "codex-x86_64-unknown-linux-musl";
      hash = "sha256-jAFcYjyj8VfXa266bt37sxIx2Dvt5fPguhXv9Agw81U=";
      host.asset = "codex-code-mode-host-x86_64-unknown-linux-musl";
      host.hash = "sha256-QaaXWXyUzxiVTz7HT91WTg5/iUg46+1VL4cuvX9NnSA=";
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
