{ lib
, stdenvNoCC
, fetchurl
, makeWrapper
, ripgrep
, bubblewrap
,
}:

let
  version = "0.181.0-alpha.34";

  sources = {
    aarch64-darwin = {
      asset = "codex-aarch64-apple-darwin";
      hash = "sha256-VMtN9Qm/ouqPzweM7e/V1jgOAIeX2rMxx2Bx3QaT4Dg=";
      host.asset = "codex-code-mode-host-aarch64-apple-darwin";
      host.hash = "sha256-ns/x9pJv25r+qxHiarXB57jHah83F75mV/MCOfBnFGA=";
    };
    x86_64-darwin = {
      asset = "codex-x86_64-apple-darwin";
      hash = "sha256-jfP1HjZ+0SqgqnGpCUCIXqvoqzxG0QURu/9RWXU+Cv8=";
      host.asset = "codex-code-mode-host-x86_64-apple-darwin";
      host.hash = "sha256-Yaz8+3LRJ/TyPwPHdM1V/inNcwuRT1F5ndJBwYLMcjs=";
    };
    aarch64-linux = {
      asset = "codex-aarch64-unknown-linux-musl";
      hash = "sha256-pyo/X3WWdDbt3+S1Yu7wruTUJ22EhKMg24VRNO+k410=";
      host.asset = "codex-code-mode-host-aarch64-unknown-linux-musl";
      host.hash = "sha256-lSEHZ7csjNHDyghhfVmRAAatQOfg2RXndVUBfdBJfjk=";
    };
    x86_64-linux = {
      asset = "codex-x86_64-unknown-linux-musl";
      hash = "sha256-EN6ptHB+Y2/+lP5sqVklkyLrUHEyTdifAAKm/dYrCMA=";
      host.asset = "codex-code-mode-host-x86_64-unknown-linux-musl";
      host.hash = "sha256-sGukpW77m/dyo/I+qBYmOK9jfBVIvAS4V2IoOBpJQkU=";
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
