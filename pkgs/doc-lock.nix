{ lib
, stdenv
, stdenvNoCC
, fetchurl
, writeText
, makeBinaryWrapper
, ast-grep
, git
, bun
, tree-sitter-grammars
}:

let
  sgconfig = writeText "doc-lock-sgconfig.yml" ''
    customLanguages:
      zig:
        libraryPath: ${tree-sitter-grammars.tree-sitter-zig}/parser
        extensions: [zig]
  '';

  source = ../modules/home/doc-lock/doc-lock.ts;
  native = stdenv.hostPlatform.system == "aarch64-darwin";

  scriptcVersion = "0.5.0";
  scriptcParts = {
    cli = "sha256-tNuIBOtGwuGfPShLetxspWdGkTAiK0UNqC+yLR5zlKs=";
    llvm = "sha256-VdO4/8puhTVkloVYKXcIHfA//mw8pnf8X9VrHYjv7Ro=";
    runtime = "sha256-5Yigh19XowhV6wddVDySonQDO69knuv/WpIIXVizMbk=";
  };

  scriptc = stdenvNoCC.mkDerivation {
    pname = "scriptc-toolchain";
    version = scriptcVersion;
    dontUnpack = true;
    installPhase = lib.concatStrings
      (lib.mapAttrsToList
        (part: hash:
          let
            tarball = fetchurl {
              url = "https://registry.npmjs.org/@scriptc/${part}-darwin-arm64/-/${part}-darwin-arm64-${scriptcVersion}.tgz";
              inherit hash;
            };
          in
          ''
            mkdir -p $out/node_modules/@scriptc/${part}-darwin-arm64
            tar -xzf ${tarball} -C $out/node_modules/@scriptc/${part}-darwin-arm64 --strip-components=1
          '')
        scriptcParts) + ''
      cli=$out/node_modules/@scriptc/cli-darwin-arm64/dist
      chmod +x $cli/bin/scriptc $cli/lib/typescript/lib/tsc $cli/lib/tsc-ts/lib/tsc-ts
      chmod +x $out/node_modules/@scriptc/llvm-darwin-arm64/bin/*
    '';
  };

  runtimePath = lib.makeBinPath [ ast-grep git ];
in
stdenv.mkDerivation {
  pname = "doc-lock";
  version = "2";
  dontUnpack = true;
  nativeBuildInputs = [ makeBinaryWrapper ];

  buildPhase = lib.optionalString native ''
    runHook preBuild
    export HOME=$TMPDIR
    cp ${source} doc-lock.ts
    ${scriptc}/node_modules/@scriptc/cli-darwin-arm64/dist/bin/scriptc build doc-lock.ts -o doc-lock
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
  '' + (if native then ''
    install -Dm755 doc-lock $out/libexec/doc-lock
    makeWrapper $out/libexec/doc-lock $out/bin/doc-lock \
  '' else ''
    install -Dm644 ${source} $out/libexec/doc-lock.ts
    makeWrapper ${lib.getExe bun} $out/bin/doc-lock --add-flags $out/libexec/doc-lock.ts \
  '') + ''
      --prefix PATH : ${runtimePath} \
      --set DOC_LOCK_SGCONFIG ${sgconfig}
    runHook postInstall
  '';

  meta = {
    description = "Edit gate that keeps coding agents from changing comments and Markdown outside docs work";
    mainProgram = "doc-lock";
  };
}
