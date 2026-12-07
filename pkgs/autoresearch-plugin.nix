{ lib
, stdenvNoCC
, fetchFromGitHub
, bun
}:

stdenvNoCC.mkDerivation {
  pname = "autoresearch-plugin";
  version = "2.2.0-harness.1-unstable-2026-12-03";

  src = fetchFromGitHub {
    owner = "fpcMotif";
    repo = "pi-autoresearch";
    rev = "c5ca8baf838e15f0137b36c6a6aaa66ed3e45405";
    hash = "sha256-lirQz0UwhrthayGcncahBNLfwasYmNelFRSyE5+EYdU=";
  };

  dontBuild = true;

  installPhase = ''
    runHook preInstall
    mkdir -p $out
    cp -r .antigravity-plugin .claude-plugin assets commands extensions harness skills \
      hooks.json mcp_config.json package.json LICENSE README.md $out/
    substituteInPlace $out/hooks.json $out/mcp_config.json $out/harness/bin/autoresearch \
      --replace-quiet '"bun ' '"${lib.getExe bun} ' \
      --replace-quiet '"command": "bun"' '"command": "${lib.getExe bun}"' \
      --replace-quiet 'exec bun ' 'exec ${lib.getExe bun} '
    substituteInPlace $out/harness/hook.ts \
      --replace-fail 'if (loop.mode === "off" || !fs.existsSync(sessionFilePath(workDir, "log"))) return;' \
                     'if (loop.mode !== "on" || !fs.existsSync(sessionFilePath(workDir, "log"))) return;'
    mkdir -p $out/skills/autoresearch
    {
      printf -- '---\nname: autoresearch\n'
      grep -m1 '^description:' commands/autoresearch.md
      printf -- '---\n'
      awk 'n >= 2 { print } /^---$/ { n++ }' commands/autoresearch.md | sed 's/\$ARGUMENTS/<arguments>/g'
    } > $out/skills/autoresearch/SKILL.md
    runHook postInstall
  '';

  meta = {
    description = "pi-autoresearch v2 packaged as a Claude Code and Antigravity plugin";
    homepage = "https://github.com/fpcMotif/pi-autoresearch";
    license = lib.licenses.mit;
    platforms = lib.platforms.all;
  };
}
