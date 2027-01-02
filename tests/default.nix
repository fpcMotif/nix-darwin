{ inputs, system, self }:

let
  pkgs = import inputs.nixpkgs {
    inherit system;
    overlays = (import ../lib/overlays.nix { inherit inputs; }).all;
    config.allowUnfree = true;
  };
  inherit (pkgs) lib;

  callTest = path: extraArgs: import path ({ inherit inputs system pkgs lib self; } // extraArgs);

  shellTest = name: { script, inputs, args ? [ ] }:
    pkgs.runCommand name { nativeBuildInputs = [ pkgs.bash ] ++ inputs; } ''
      bash ${script} ${lib.concatMapStringsSep " " (arg: "${arg}") args}
      touch $out
    '';

  onlyOn = platform: name: test:
    if (platform == "darwin") == pkgs.stdenv.hostPlatform.isDarwin then test
    else
      pkgs.runCommand "${name}-skipped" { } ''
        echo "Skipping ${platform}-only ${name} on ${system}"
        touch $out
      '';

  # Host "f" with the experimental workspace backend, the way its user would
  # select it. Evaluated once and shared by every check that reads it.
  darwinDojjo = self.darwinConfigurations."f".extendModules {
    modules = [{ home-manager.users.martinfan.martin.development.workspaceBackend = "dojjo"; }];
  };

  readmeTestNames = lib.concatMap
    (line:
      let row = builtins.match "\\| `([a-z0-9-]+)`.*" line;
      in if row == null then [ ] else row)
    (lib.splitString "\n" (builtins.readFile ./README.md));
in
lib.fix (checks: {
  unit-tests-readme =
    let
      registered = builtins.attrNames checks;
      missing = lib.subtractLists readmeTestNames registered;
      unknown = lib.subtractLists registered readmeTestNames;
    in
    pkgs.runCommand "unit-tests-readme" { } (
      if missing == [ ] && unknown == [ ] then "touch $out"
      else ''
        echo "tests/README.md table is missing: ${toString missing}" >&2
        echo "tests/README.md table names unregistered checks: ${toString unknown}" >&2
        exit 1
      ''
    );

  smoke = pkgs.runCommand "smoke-test" { } ''
    echo "PASS test infrastructure OK on ${system}"
    touch $out
  '';

  # Unit tests
  unit-mksystem = callTest ./unit/mksystem-test.nix { };
  unit-overlay = callTest ./unit/overlay-test.nix { };
  unit-format = callTest ./unit/format-test.nix { };
  unit-auto-update = shellTest "unit-auto-update" {
    script = ./unit/auto-update-test.sh;
    inputs = [ pkgs.gnugrep pkgs.jq pkgs.perl ];
    args = [ ../scripts/lib/auto-update.sh ../modules/darwin/auto-switch.nix ../pkgs ../scripts ../.github ];
  };
  unit-justfile = shellTest "unit-justfile" {
    script = ./unit/justfile-test.sh;
    inputs = [ pkgs.gnugrep pkgs.gawk ];
    args = [ ../justfile ];
  };
  unit-build-workflow = shellTest "unit-build-workflow" {
    script = ./unit/build-workflow-test.sh;
    inputs = [ pkgs.gnugrep pkgs.shellcheck pkgs.martin.arbitre-bin ];
    args = [ ../.github/workflows/build.yml ../.github ];
  };
  unit-rolling-pins = shellTest "unit-rolling-pins" {
    script = ./unit/rolling-pins-test.sh;
    inputs = [ pkgs.gnugrep ];
    args = [ ../pkgs ../scripts ];
  };
  unit-git-merge-pkgnix = shellTest "unit-git-merge-pkgnix" {
    script = ./unit/git-merge-pkgnix-test.sh;
    inputs = [ pkgs.git pkgs.jq pkgs.gnugrep pkgs.gnused pkgs.diffutils pkgs.coreutils ];
    args = [ ../scripts ];
  };

  # Current-state integrity for the maintained documents: file-level checks
  # fast enough to run on every change.
  unit-adr-files = shellTest "unit-adr-files" {
    script = ./unit/adr-files-test.sh;
    inputs = [ pkgs.findutils pkgs.gnugrep ];
    args = [ ../docs/adr ];
  };
  unit-adr-numbers = shellTest "unit-adr-numbers" {
    script = ./unit/adr-numbers-test.sh;
    inputs = [ pkgs.findutils pkgs.gnugrep ];
    args = [ ../docs/adr ];
  };
  # Link targets can sit anywhere in the repo, so this one reads the whole
  # flake source.
  unit-doc-links = shellTest "unit-doc-links" {
    script = ./unit/doc-links-test.sh;
    inputs = [ pkgs.findutils pkgs.gawk ];
    args = [ self ];
  };
  unit-doc-recipes = shellTest "unit-doc-recipes" {
    script = ./unit/doc-recipes-test.sh;
    inputs = [ pkgs.findutils pkgs.gnugrep pkgs.gnused ];
    args = [ self ];
  };
  unit-nix-lint-rules = shellTest "unit-nix-lint-rules" {
    script = ./unit/nix-lint-rules-test.sh;
    inputs = [ pkgs.findutils pkgs.gnugrep pkgs.gnused pkgs.statix pkgs.deadnix ];
    args = [ self ];
  };
  unit-doc-checks-fixtures = shellTest "unit-doc-checks-fixtures" {
    script = ./unit/doc-checks-fixtures-test.sh;
    inputs = [ pkgs.findutils pkgs.gnugrep pkgs.gawk ];
    args = [ ./unit/adr-files-test.sh ./unit/adr-numbers-test.sh ./unit/doc-links-test.sh ];
  };
  unit-agent-guides = callTest ./unit/agent-guides-test.nix { };
  unit-shell-guard = pkgs.runCommand "unit-shell-guard"
    {
      nativeBuildInputs = [ pkgs.bash pkgs.zsh pkgs.bun pkgs.jq pkgs.gnugrep pkgs.gnused pkgs.gawk pkgs.zoxide ];
    } ''
    bash ${../modules/home/claude/hooks/shell-guard-test.sh} ${pkgs.martin.claude-hooks}/bin/shell-guard
    bun ${./unit/shell-guard-oracle.js} ${pkgs.martin.claude-hooks}/bin/shell-guard
    bash ${./unit/try-rules-test.sh} ${pkgs.martin.claude-hooks}/bin ${../scripts/try-rules.ts}
    touch $out
  '';
  unit-search-guard = shellTest "unit-search-guard" {
    script = ../modules/home/claude/hooks/search-guard-test.sh;
    inputs = [ pkgs.jq pkgs.gnugrep pkgs.gnused pkgs.coreutils ];
    args = [ "${pkgs.martin.claude-hooks}/bin/search-guard" ];
  };
  unit-agy-guard = shellTest "unit-agy-guard" {
    script = ../modules/home/antigravity/agy-guard-test.sh;
    inputs = [ pkgs.jq pkgs.gnugrep pkgs.gnused pkgs.gawk pkgs.zoxide pkgs.coreutils ];
    args = [ "${pkgs.martin.claude-hooks}/bin/agy-guard" "${pkgs.martin.claude-hooks}/bin/shell-guard" ];
  };
  unit-browser-file-guard = shellTest "unit-browser-file-guard" {
    script = ../modules/home/claude/hooks/browser-file-guard-test.sh;
    inputs = [ pkgs.jq pkgs.gnugrep ];
    args = [ "${pkgs.martin.claude-hooks}/bin/browser-file-guard" ];
  };
  unit-repl-cap = shellTest "unit-repl-cap" {
    script = ../modules/home/claude/hooks/repl-cap-test.sh;
    inputs = [ pkgs.jq pkgs.coreutils pkgs.gnugrep pkgs.findutils ];
    args = [ "${pkgs.martin.claude-hooks}/bin/repl-cap" ];
  };
  unit-repl-guard = shellTest "unit-repl-guard" {
    script = ../modules/home/claude/hooks/repl-guard-test.sh;
    inputs = [ pkgs.jq pkgs.coreutils pkgs.gnugrep ];
    args = [ "${pkgs.martin.claude-hooks}/bin/repl-guard" ];
  };
  unit-task-sweep = shellTest "unit-task-sweep" {
    script = ../modules/home/claude/hooks/task-sweep-test.sh;
    inputs = [ pkgs.jq pkgs.coreutils pkgs.gnugrep ];
    args = [ "${pkgs.martin.claude-hooks}/bin/task-sweep" ];
  };
  unit-pr-body-guard = shellTest "unit-pr-body-guard" {
    script = ../modules/home/claude/hooks/pr-body-guard-test.sh;
    inputs = [ pkgs.jq pkgs.gnugrep pkgs.gnused pkgs.coreutils ];
    args = [ "${pkgs.martin.claude-hooks}/bin/pr-body-guard" ];
  };
  unit-context-handoff = shellTest "unit-context-handoff" {
    script = ../modules/home/claude/hooks/context-handoff-test.sh;
    inputs = [ pkgs.jq pkgs.coreutils ];
    args = [ "${pkgs.martin.claude-hooks}/bin/context-handoff" ];
  };
  unit-shell-routing = shellTest "unit-shell-routing" {
    script = ../modules/home/claude/hooks/shell-routing-test.sh;
    inputs = [ pkgs.jq pkgs.gnugrep ];
    args = [ "${pkgs.martin.claude-hooks}/bin/shell-routing" ../modules/home/claude/adapter.md ];
  };
  unit-statusline = shellTest "unit-statusline" {
    script = ../modules/home/claude/hooks/statusline-test.sh;
    inputs = [ pkgs.git pkgs.coreutils ];
    args = [ "${pkgs.martin.claude-hooks}/bin/statusline" ];
  };
  unit-agent-checkout = shellTest "unit-agent-checkout" {
    script = ../modules/home/workspace-backend/agent-checkout-test.sh;
    inputs = [ pkgs.jq pkgs.git pkgs.jujutsu pkgs.coreutils pkgs.gawk pkgs.gnugrep ];
    args = [ (lib.getExe pkgs.martin.agent-checkout) ];
  };
  unit-worktrunk-marker = onlyOn "darwin" "unit-worktrunk-marker"
    (shellTest "unit-worktrunk-marker" {
      script = ./unit/worktrunk-marker-test.sh;
      inputs = [ pkgs.git pkgs.coreutils ];
      args = [ self.darwinConfigurations."f".config.home-manager.users.martinfan.home.file.".claude/hooks/worktrunk-marker.sh".source ];
    });
  unit-doc-lock = shellTest "unit-doc-lock" {
    script = ../modules/home/doc-lock/doc-lock-test.sh;
    inputs = [ pkgs.jq pkgs.git pkgs.jujutsu pkgs.coreutils pkgs.python3 ];
    args = [ (lib.getExe pkgs.martin.doc-lock) ];
  };
  unit-comment-lint = pkgs.runCommand "unit-comment-lint" { nativeBuildInputs = [ pkgs.martin.doc-lock ]; } ''
    cd ${self}
    bash tests/unit/comment-lint-test.sh
    doc-lock lint
    touch $out
  '';
  unit-jj-pr = shellTest "unit-jj-pr" {
    script = ../modules/home/jj-pr/jj-pr-test.sh;
    inputs = [ pkgs.git pkgs.gnugrep pkgs.jujutsu pkgs.coreutils ];
    args = [ (lib.getExe pkgs.martin.jj-pr) ];
  };
  unit-gh-repo-facts = shellTest "unit-gh-repo-facts" {
    script = ../modules/home/gh-repo-facts/gh-repo-facts-test.sh;
    inputs = [ pkgs.jq pkgs.coreutils ];
    args = [ (lib.getExe pkgs.martin.gh-repo-facts) ];
  };
  unit-doc-lock-extension = pkgs.runCommand "unit-doc-lock-extension" { nativeBuildInputs = [ pkgs.bun pkgs.git ]; } ''
    export HOME=$TMPDIR
    bun ${../modules/home/doc-lock/agent-extension-test.ts} ${pkgs.martin.doc-lock-extension}
    touch $out
  '';
  unit-signpost = pkgs.runCommand "unit-signpost" { nativeBuildInputs = [ pkgs.bun ]; } ''
    export HOME=$TMPDIR
    cp ${../modules/home/signpost/signpost.test.ts} signpost.test.ts
    SIGNPOST_BIN=${lib.getExe pkgs.martin.signpost} bun test ./signpost.test.ts
    touch $out
  '';
  unit-swarm-run = pkgs.runCommand "unit-swarm-run" { nativeBuildInputs = [ pkgs.martin.swarm-run pkgs.jq pkgs.git pkgs.coreutils pkgs.gnugrep ]; } ''
    set -euo pipefail
    work="$TMPDIR/swarm-run-check"
    mkdir -p "$work/ws/out"

    printf '{"tasks":[{"id":"a","cmd":"printf ok > %s/a.out","verify_cmd":"grep -qx ok %s/a.out","required_artifacts":["%s/a.out"]},{"id":"b","deps":["a"],"cmd":"test -f %s/a.out && printf ok > %s/b.out","output_file":"%s/b.out"},{"id":"c","deps":["a"],"cmd":"test -f %s/a.out && printf ok > %s/c.out","output_file":"%s/c.out"}]}\n' \
      "$work" "$work" "$work" "$work" "$work" "$work" "$work" "$work" "$work" > "$work/dag-ok.json"
    dag_ok=$(swarm-run dag "$work/dag-ok.json" --concurrency 4 --out-dir "$work/logs-ok")
    printf '%s\n' "$dag_ok" | jq -e '.completeness_ok == true and .passed == 3 and .failed == 0' >/dev/null

    dag_stdin=$(printf '{"tasks":[{"id":"st","cmd":"printf ok > %s/st.out","required_artifacts":["%s/st.out"]}]}' "$work" "$work" \
      | swarm-run dag - --out-dir "$work/logs-stdin")
    printf '%s\n' "$dag_stdin" | jq -e '.completeness_ok == true and .passed == 1 and .failed == 0' >/dev/null

    cmd_ok=$(swarm-run cmd --named --concurrency 4 --out-dir "$work/logs-cmd" \
      "one=printf hello-one" \
      "two=printf hello-two")
    printf '%s\n' "$cmd_ok" | jq -e '.completeness_ok == true and .passed == 2 and .failed == 0 and (.results | length) == 2' >/dev/null

    printf 'package p\nfunc Foo() {}\nfunc Bar() {}\n' > "$work/ws/a.go"
    recon_ok=$(swarm-run recon "$work/ws" --files a.go)
    printf '%s\n' "$recon_ok" | jq -e '(.files | length) == 1 and .files[0].exists == true' >/dev/null

    spans_ok=$(swarm-run spans --dir "$work/ws" a.go:1:2 a.go:2:3)
    printf '%s\n' "$spans_ok" | jq -e '.total_files == 1 and .items[0].mode == "spans" and (.items[0].blocks | length) == 1 and .items[0].blocks[0].start_line == 1 and .items[0].blocks[0].end_line == 3' >/dev/null

    spans_grep=$(swarm-run spans --dir "$work/ws" --grep "func (Foo|Bar)")
    printf '%s\n' "$spans_grep" | jq -e '.total_matches == 2 and .total_files == 1' >/dev/null

    mkdir -p "$work/vproj"
    printf '{"name":"v","scripts":{"typecheck":"true","lint":"true"}}' > "$work/vproj/package.json"
    vplan_ok=$(swarm-run verify "$work/vproj" --plan)
    printf '%s\n' "$vplan_ok" | jq -e '.planned_only == true and .total == 2 and (.checks | map(.id)) == ["typecheck","lint"]' >/dev/null

    query_ok=$(printf '{"cwd":"%s/ws","queries":[{"id":"o","kind":"outline","paths":["a.go"]},{"id":"f","kind":"files","target":"a.go"}]}' "$work" | swarm-run query -)
    printf '%s\n' "$query_ok" | jq -e '.total == 2 and (.results[0].output | contains("func Foo"))' >/dev/null

    edit_ok=$(jq -cn --arg cwd "$work/ws" '{cwd:$cwd,edits:[{path:"a.go",hunks:[{target:"func Foo() {}",replacement:"func Foo() int { return 7 }"}]}],verify:"grep -q \"return 7\" a.go"}' | swarm-run edit -)
    printf '%s\n' "$edit_ok" | jq -e '.complete == true and .applied == 1 and .verify.status == "PASS"' >/dev/null

    mcp_ok=$(printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"rootUri":"file://%s/ws"}}\n{"jsonrpc":"2.0","id":2,"method":"tools/list"}\n' "$work" | swarm-run mcp)
    printf '%s\n' "$mcp_ok" | jq -se 'length == 2 and (.[1].result.tools | length) == 3' >/dev/null

    mkdir -p "$work/slice-ok/sub" "$work/slice-overlap/sub"
    git -C "$work/slice-ok" init -q
    git -C "$work/slice-ok" config user.email t@t.local
    git -C "$work/slice-ok" config user.name t
    printf 'init\n' > "$work/slice-ok/README"
    git -C "$work/slice-ok" add README && git -C "$work/slice-ok" commit -qm init
    printf 'ok' > "$work/slice-ok/sub/done.txt"
    gate_ok=$(printf '{"slices":[{"id":"s1","workspace":"%s/slice-ok","owned_globs":["sub/**"],"required_files":["sub/done.txt"],"verify_cmd":"grep -qx ok sub/done.txt"}]}' "$work" \
      | swarm-run gate - --out-dir "$work/logs-gate")
    printf '%s\n' "$gate_ok" | jq -e '.completeness_ok == true and .disjoint_ok == true and .passed == 1' >/dev/null

    git -C "$work/slice-overlap" init -q
    git -C "$work/slice-overlap" config user.email t@t.local
    git -C "$work/slice-overlap" config user.name t
    printf 'init\n' > "$work/slice-overlap/README"
    git -C "$work/slice-overlap" add README && git -C "$work/slice-overlap" commit -qm init
    printf 'dup' > "$work/slice-overlap/sub/done.txt"
    if printf '{"slices":[{"id":"s1","workspace":"%s/slice-ok","owned_globs":["sub/**"]},{"id":"s2","workspace":"%s/slice-overlap","owned_globs":["sub/**"]}]}' "$work" "$work" \
      | swarm-run gate - --out-dir "$work/logs-gate-ov" >"$work/gate-ov.json"; then
      echo "expected overlapping gate to fail" >&2
      exit 1
    fi
    jq -e '.disjoint_ok == false and (.overlaps | length) == 1' "$work/gate-ov.json" >/dev/null

    printf '{"tasks":[{"id":"miss","cmd":"true","required_artifacts":["%s/never.out"]}]}\n' "$work" > "$work/dag-miss.json"
    if swarm-run dag "$work/dag-miss.json" --out-dir "$work/logs-miss" >"$work/miss.json"; then
      echo "expected missing artifact dag to fail" >&2
      exit 1
    fi
    jq -e '.completeness_ok == false and .failed == 1' "$work/miss.json" >/dev/null

    printf '1\n' > "$work/fail.flag"
    printf '{"tasks":[{"id":"s1","cmd":"printf x >> %s/s1.runs && printf ok > %s/s1.out","required_artifacts":["%s/s1.out"]},{"id":"s2","deps":["s1"],"cmd":"if [ -f %s/fail.flag ]; then exit 1; fi; printf ok > %s/s2.out","required_artifacts":["%s/s2.out"]}]}\n' \
      "$work" "$work" "$work" "$work" "$work" "$work" > "$work/dag-resume.json"
    if swarm-run dag "$work/dag-resume.json" --resume "$work/dag-state.json" --out-dir "$work/logs-r1" >/dev/null; then
      echo "expected initial resume dag to fail on s2" >&2
      exit 1
    fi
    rm -f "$work/fail.flag"
    resumed=$(swarm-run dag "$work/dag-resume.json" --resume "$work/dag-state.json" --out-dir "$work/logs-r2")
    printf '%s\n' "$resumed" | jq -e '.completeness_ok == true and .cached == 1 and .passed == 1 and .failed == 0' >/dev/null
    [ "$(wc -c < "$work/s1.runs" | tr -d ' ')" = "1" ]

    printf '%s\n' \
      '#!/bin/sh' \
      'set -eu' \
      'id="$1"' \
      'out="$2"' \
      'flag="$3"' \
      'if [ "$id" = "s2" ] && [ -f "$flag" ]; then' \
      '  rm -f "$flag"' \
      '  printf "{bad" > "$out"' \
      '  exit 0' \
      'fi' \
      'printf "{\"shard_id\":\"%s\",\"status\":\"ok\"}\n" "$id" > "$out"' \
      > "$work/shard.sh"
    chmod +x "$work/shard.sh"
    touch "$work/shard.bad"
    printf '{"cmd_template":"%s/shard.sh {shard_id} {output_file} %s/shard.bad","workspace":"%s/ws","required_fields":["shard_id","status"],"concurrency":3,"max_retries":1,"shards":[{"shard_id":"s1","output_file":"out/s1.json"},{"shard_id":"s2","output_file":"out/s2.json"},{"shard_id":"s3","output_file":"out/s3.json"}]}\n' \
      "$work" "$work" "$work" > "$work/fanout.json"
    fan1=$(swarm-run fanout "$work/fanout.json" --resume "$work/fanout-state.json" --out-dir "$work/flogs1")
    printf '%s\n' "$fan1" | jq -e '.completeness_ok == true and .passed == 3 and .retried == 1 and (.missing_shards | length) == 0' >/dev/null
    fan2=$(swarm-run fanout "$work/fanout.json" --resume "$work/fanout-state.json" --out-dir "$work/flogs2")
    printf '%s\n' "$fan2" | jq -e '.completeness_ok == true and .cached == 3 and .passed == 0' >/dev/null

    bench=$(swarm-run bench --tasks 40 --work-ms 30 --concurrency 40)
    printf '%s\n' "$bench" | jq -e '.completeness_ok == true and .speedup > 5' >/dev/null

    skill_doc=${../modules/home/skills/user/fast-orchestration/SKILL.md}
    grep -qF -- '--files src/a.ts,src/b.ts' "$skill_doc"
    grep -qF '"owned_globs"' "$skill_doc"
    grep -qF '"shard_id"' "$skill_doc"
    grep -qF '"cmd_template"' "$skill_doc"
    if grep -qE -- '--files [^,[:space:]]+ [^-[:space:]]' "$skill_doc"; then
      echo "fast-orchestration SKILL.md uses space-separated --files" >&2
      exit 1
    fi
    if grep -qF '"expected":' "$skill_doc"; then
      echo "fast-orchestration SKILL.md uses stale gate schema" >&2
      exit 1
    fi
    touch "$out"
  '';
  unit-claude-settings-ownership = callTest ./unit/claude-settings-ownership-test.nix { };
  unit-cleanup-legacy-dotfiles = onlyOn "darwin" "unit-cleanup-legacy-dotfiles"
    (shellTest "unit-cleanup-legacy-dotfiles" {
      script = ./unit/cleanup-legacy-dotfiles-test.sh;
      inputs = [ pkgs.coreutils ];
      args = [
        (pkgs.writeText "cleanup-legacy-dotfiles.sh"
          self.darwinConfigurations."f".config.home-manager.users.martinfan.home.activation.cleanupLegacyDotfiles.data)
        "${pkgs.coreutils}/bin/true"
      ];
    });
  unit-fast-home-files = onlyOn "darwin" "unit-fast-home-files" (
    let
      homeFiles = self.darwinConfigurations."f".config.home-manager.users.martinfan.home-files;
    in
    pkgs.runCommand "unit-fast-home-files" { nativeBuildInputs = [ pkgs.findutils pkgs.diffutils ]; } ''
      listing() { (cd "$1" && find . -printf '%P\t%y\t%m\t%l\n' | LC_ALL=C sort); }
      listing ${homeFiles} > fast.lst
      listing ${homeFiles.upstream} > upstream.lst
      sed -i 's|${homeFiles.upstream}|${homeFiles}|g' upstream.lst
      [ "$(wc -l < fast.lst)" -gt 1 ]
      diff -u upstream.lst fast.lst
      diff -r --no-dereference ${homeFiles.upstream} ${homeFiles}
      touch $out
    ''
  );

  # Drives wt and djo through create, switch, list, remove, hooks, and a
  # backend switch in disposable repositories. It uses the config files and Zsh
  # lines host "f" ships under each backend, so it runs where "f" builds.
  unit-workspace-backend-lifecycle = onlyOn "darwin" "unit-workspace-backend-lifecycle" (
    let
      user = "martinfan";
      worktrunkHome = self.darwinConfigurations.f.config.home-manager.users.${user};
      dojjoHome = darwinDojjo.config.home-manager.users.${user};
      zshSourceLines = home: marker: pkgs.writeText "${marker}-lines"
        (lib.concatMapStrings (line: line + "\n")
          (builtins.filter (lib.hasInfix marker) (lib.splitString "\n" home.programs.zsh.initContent)));
    in
    pkgs.runCommand "unit-workspace-backend-lifecycle"
      {
        nativeBuildInputs = [
          pkgs.bash
          pkgs.git
          pkgs.jq
          pkgs.zsh
          worktrunkHome.programs.jujutsu.package
          worktrunkHome.programs.worktrunk.package
          pkgs.martin.dojjo-bin
        ];
      }
      ''
        bash ${./unit/workspace-backend-lifecycle-test.sh} \
          ${worktrunkHome.xdg.configFile."worktrunk/config.toml".source} \
          ${zshSourceLines worktrunkHome "-worktrunk-init.zsh"} \
          ${dojjoHome.xdg.configFile."dojjo/config.toml".source} \
          ${zshSourceLines dojjoHome "-dojjo-init.zsh"}
        touch $out
      ''
  );
  unit-skill-router = callTest ./unit/skill-router-test.nix { };
  unit-skill-drift = callTest ./unit/skill-drift-test.nix { };
  unit-pstack-drift = callTest ./unit/pstack-drift-test.nix { };
  unit-pstack-commands =
    let pstack = import ../modules/home/claude/pstack.nix { inherit lib pkgs inputs; };
    in shellTest "unit-pstack-commands" {
      script = ./unit/pstack-commands-test.sh;
      inputs = [ pkgs.jq pkgs.gnugrep pkgs.gnused pkgs.gawk pkgs.zoxide pkgs.coreutils ];
      args = [ "${pkgs.martin.claude-hooks}/bin/shell-guard" ]
        ++ [ "${pstack.pstackDrvs.poteto-mode}/references/agy-tools.md" ]
        ++ map (drv: "${drv}/SKILL.md") (builtins.attrValues pstack.pstackDrvs);
    };
  unit-pstack-playbooks =
    let pstack = import ../modules/home/claude/pstack.nix { inherit lib pkgs inputs; };
    in pkgs.runCommandLocal "unit-pstack-playbooks" { nativeBuildInputs = [ pstack.pstackCheckPlaybooks ]; } ''
      export HOME="$TMPDIR/home"
      mkdir -p "$HOME/.agents/playbooks" "$TMPDIR/work" "$TMPDIR/bad/.agents/playbooks"
      cp ${../modules/home/claude/playbooks}/*.md "$HOME/.agents/playbooks/"
      report=$(check-playbooks "$TMPDIR/work")
      printf '%s\n' "$report"
      grep -qF "Every project playbook matches this pstack's playbooks." <<<"$report"
      shown=$(check-playbooks --show "$TMPDIR/work")
      grep -qF 'extends: bug-fix' <<<"$shown"
      printf '%s\n' \
        '---' \
        'extends: feature' \
        'when: negative test' \
        '---' \
        "" \
        '- **Before** "Missing anchor text" fail' \
        > "$TMPDIR/bad/.agents/playbooks/broken-ext.md"
      if check-playbooks "$TMPDIR/bad" >/dev/null 2>&1; then
        echo "expected check-playbooks to fail on broken anchor" >&2
        exit 1
      fi
      touch "$out"
    '';
  unit-atuin-port-hook = shellTest "unit-atuin-port-hook" {
    script = ./unit/atuin-port-hook-test.sh;
    inputs = [ pkgs.martin.atuin-bin pkgs.coreutils pkgs.findutils ];
    args = [ (lib.getExe pkgs.martin.atuin-port-hook) ];
  };

  # Load the rendered zshrc in a sandboxed zsh to verify keymap tables across
  # default, null-dirjump, and disabled search scenarios.
  unit-zsh-vi-mode =
    let
      zshEval = overrides: (import ./lib/zsh-module-eval.nix { inherit pkgs lib; }) overrides;
      mkInit = name: overrides:
        pkgs.writeText "unit-zsh-vi-mode-initContent-${name}"
          (zshEval overrides).programs.zsh.initContent;
      run = scenario: initFile: ''
        SCENARIO=${scenario} bash ${./unit/zsh-vi-mode-test.sh} ${initFile} ${pkgs.fzf} ${pkgs.martin.atuin-bin}
      '';
    in
    pkgs.runCommand "unit-zsh-vi-mode"
      {
        nativeBuildInputs = [ pkgs.bash pkgs.zsh pkgs.gnugrep ];
      }
      ''
        ${run "default" (mkInit "default" { })}
        ${run "null-dirjump" (mkInit "null-dirjump" { dirJumpNull = true; })}
        ${run "off" (mkInit "off" { searchEnable = false; })}
        touch $out
      '';

  # Module-level evals of the agent surface, workspace backend, and zsh
  # toggles. They need no host, so they run apart from the host eval.
  unit-module-seams = callTest ./unit/module-seams-test.nix { };

  # Integration tests
  integration-configurations-eval =
    if pkgs.stdenv.hostPlatform.isDarwin then
      callTest ./integration/configurations-eval-test.nix
        {
          evalScope = "darwin";
          darwinConfigurationInput = self.darwinConfigurations."f";
          darwinDojjoConfigurationInput = darwinDojjo;
        }
    else
      callTest ./integration/configurations-eval-test.nix {
        evalScope = "nixos";
        x230ConfigurationInput = self.nixosConfigurations.x230;
        vmConfigurationInput = self.nixosConfigurations.vm-aarch64-utm;
      };

  # Evaluating Linux configs forces agent-skills IFD, so skip on Darwin and run
  # on the x86_64-linux CI builder.
  integration-home-linux-purity = onlyOn "linux" "integration-home-linux-purity"
    (callTest ./integration/home-linux-purity-test.nix {
      x230ConfigurationInput = self.nixosConfigurations.x230;
      vmConfigurationInput = self.nixosConfigurations.vm-aarch64-utm;
    });

  # Darwin-only: exact-value lock-in for the macOS settings host "f" commits to.
  # macOS settings have no meaning on the NixOS hosts, so this is a no-op skip
  # off-darwin (the CI matrix still runs it on its native macOS builder).
  integration-darwin-settings = onlyOn "darwin" "integration-darwin-settings"
    (callTest ./integration/darwin-settings-test.nix {
      darwinConfigurationInput = self.darwinConfigurations."f";
    });


  smoke-build-oh-my-pi = onlyOn "darwin" "smoke-build-oh-my-pi"
    (pkgs.runCommand "smoke-build-oh-my-pi" { } ''
      echo "Building oh-my-pi as a Darwin smoke test..."
      test -x ${pkgs.martin.oh-my-pi}/bin/omp
      touch $out
    '');

  smoke-build-agent-trace = pkgs.runCommand "smoke-build-agent-trace" { } ''
    echo "Building tools/agent-trace/go..."
    test -x ${lib.getExe pkgs.martin.agent-trace}
    touch $out
  '';

  smoke-build-iets = onlyOn "darwin" "smoke-build-iets"
    (pkgs.runCommand "smoke-build-iets" { } ''
      echo "Building iets..."
      test -x ${pkgs.martin.iets-classic}/bin/nix
      touch $out
    '');

  smoke-build-toolchain = pkgs.runCommand "smoke-build-toolchain" { } (
    ''
      echo "Checking required Nix-only dotfiles toolchain commands..."
      ${lib.getExe pkgs.zig} version
      ${lib.getExe pkgs.typescript} --version
      ${lib.getExe pkgs.martin.uv-bin} --version
      ${lib.getExe pkgs.ruff} --version
    ''
    # bun is shipped as the canary prebuilt (aarch64-darwin only), so validate
    # the binary that is actually installed rather than stock nixpkgs `bun`.
    + lib.optionalString pkgs.stdenv.hostPlatform.isDarwin ''
      ${lib.getExe pkgs.martin.bun-canary-bin} --version
      test -L ${pkgs.martin.bun-canary-bin}/bin/bunx
      ${lib.getExe pkgs.martin.node-nightly-bin} --version
    ''
    + ''
      touch $out
    ''
  );
})
