{ lib, pkgs, startupSections ? [ ], toolingSections ? [ ] }:

let
  renderAgentGuide = parts: lib.concatStringsSep "\n\n"
    (map (path: lib.removeSuffix "\n" (builtins.readFile path)) parts) + "\n";
  shared = {
    contract = ./shared/contract.md;
    planning = ./shared/planning.md;
    tooling = ./shared/tooling.md;
    machine = ./shared/machine.md;
    reporting = ./shared/reporting.md;
    quality = ./shared/quality.md;
    writing = ./shared/writing.md;
    documents = ./shared/documents.md;
    search = ./shared/search.md;
  };
  guidesSection = name: { toolingTarget, documentsTarget }:
    let
      languagesDir = "~/${builtins.dirOf toolingTarget}/languages";
    in
    builtins.toFile "${name}-guides.md" (''
      ## Guides

      - **Develop**: Read `~/${toolingTarget}` for shell, env, VCS, hooks, worktrees, JJ workspaces.
      - **Languages**: Read `${languagesDir}/typescript.md`, python.md, go.md, rust.md, zig.md (TypeScript, Python, Go, Rust, Zig).
    '' + lib.optionalString (documentsTarget != null) ''
      - **Documents**: Read `~/${documentsTarget}` for issues, specs, PRDs, ADRs, `GLOSSARY.md`.
    '');
  languageNames = [ "typescript" "python" "go" "rust" "zig" ];
  languageGuide = guidanceDir: language:
    let
      source = ./shared/languages + "/${language}.md";
    in
    {
      inherit source;
      target = "${guidanceDir}/languages/${language}.md";
      content = builtins.readFile source;
    };
  mkGuide = name: target: adapter: sections:
    let
      content = renderAgentGuide ((lib.optional (adapter != null) adapter) ++ sections);
    in
    {
      inherit target content;
      source = pkgs.writeText name content;
    };
  mkHost =
    { name
    , startupTarget
    , startupAdapter
    , toolingTarget
    , toolingAdapter ? null
    , documentsTarget ? null
    , extras ? { }
    , planning ? false
    , contract ? true
    , reportingSection ? shared.reporting
    , writingSection ? shared.writing
    }:
    let
      extraGuides = lib.mapAttrsToList
        (target: source: { inherit target source; content = builtins.readFile source; })
        extras;
      host =
        {
          startup = mkGuide "${name}-agents.md" startupTarget startupAdapter ([
            (guidesSection name { inherit toolingTarget documentsTarget; })
          ] ++ lib.optionals contract [
            shared.search
            shared.contract
          ] ++ [
            reportingSection
          ] ++ lib.optional planning shared.planning
          ++ lib.optional contract shared.quality ++ [
            writingSection
          ] ++ startupSections);
          tooling = mkGuide "${name}-tooling.md" toolingTarget toolingAdapter
            ([ shared.tooling shared.machine ] ++ toolingSections);
          languages = lib.genAttrs languageNames (languageGuide (builtins.dirOf toolingTarget));
        }
        // lib.optionalAttrs (documentsTarget != null) {
          documents = {
            target = documentsTarget;
            source = shared.documents;
            content = builtins.readFile shared.documents;
          };
        };
    in
    host // {
      guides = [ host.startup host.tooling ]
      ++ lib.attrValues host.languages
      ++ lib.optionals (host ? documents) [ host.documents ]
      ++ extraGuides;
      extras = extraGuides;
    };
  claudeAdapter =
    let
      original = builtins.readFile ../claude/adapter.md;
      rewritten = lib.replaceStrings
        [
          "Use `fff` (`find_files`/`grep`) for files/ids and `vesalius` (`usages`/`feature_map`) for TS/Swift callers/features. Use `codedb_explain`/`codedb_context` (`semantic=local`) for defs/tasks, and `codedb <repo> outline FILE`/`vesalius outline` for >300 lines. `.nix`/unindexed/counts/absence use `fff` or scoped `bgrep` (state scope), never `vesalius`/`codedb_explain`. `Explore` names `vesalius`/`codedb`/`bgrep`. Read `~/.claude/routing.md` for search traps, fallback commands, and `bgrep` flags."
        ]
        [
          "Call `mcp__fff__find_files`/`mcp__fff__grep`/`mcp__fff__multi_grep` by those full names for files/ids; `mcp__fff` alone is the server, not a callable tool. `vesalius` and `codedb` are shell binaries, not MCP servers, so run them through Bash: `vesalius usages|feature-map|outline --repo DIR` for TS/Swift callers/features/outlines, and `codedb <repo> file|outline|explain|callpath|context --local` for other code. `.nix`/unindexed/counts/absence use the `mcp__fff__*` tools or scoped `bgrep` (state scope), never `vesalius`/`codedb`. `Explore` names `vesalius`/`codedb`/`bgrep`. Read `~/.claude/routing.md` for traps and `bgrep` flags."
        ]
        original;
    in
    assert lib.assertMsg (rewritten != original)
      "claudeAdapter failed to match ../claude/adapter.md";
    builtins.toFile "claude-adapter.md" rewritten;
  claudeRouting =
    let
      original = builtins.readFile ../claude/routing.md;
      rewritten = lib.replaceStrings
        [
          ''
            Reference for `~/.claude/CLAUDE.md` search traps.

            ## MCP or CLI

            Cold `codedb` MCP lags while CLI is instant. On `SnapshotLoadFailed`, run `codedb <repo> outline FILE` or `search TEXT`, then pass `project=<repo>`. Fall back to scoped `bgrep`, `fd`, or Read instead of waiting.

            - **codedb**: `codedb_explain` for symbols. Pass `semantic=local` to `codedb_context`.''
        ]
        [
          ''
            ## Tools

            - **codedb**: `codedb <repo> tree|file|outline|explain|callpath|context --local`. Fall back to scoped `bgrep`, `fd`, or Read instead of waiting.
            - **vesalius**: `vesalius usages|feature-map|architecture|outline --repo <repo>`.''
        ]
        original;
    in
    assert lib.assertMsg (rewritten != original)
      "claudeRouting failed to match ../claude/routing.md";
    builtins.toFile "claude-routing.md" rewritten;
  hosts = {
    general = mkHost {
      name = "general";
      startupTarget = ".config/agent-guidance/AGENTS.md";
      startupAdapter = ./AGENTS.md;
      toolingTarget = ".config/agent-guidance/tooling.md";
      documentsTarget = ".config/agent-guidance/documents.md";
    };
    codex = mkHost {
      name = "codex";
      startupTarget = ".codex/AGENTS.md";
      startupAdapter = ./codex/AGENTS.md;
      toolingTarget = ".codex/guidance/tooling.md";
      toolingAdapter = ./codex/guidance/tooling.md;
      documentsTarget = ".codex/guidance/documents.md";
      extras.".codex/guidance/setup.md" = ./codex/guidance/setup.md;
    };
    omp = mkHost {
      name = "omp";
      startupTarget = ".omp/agent/AGENTS.md";
      startupAdapter = ./omp/agent/AGENTS.md;
      toolingTarget = ".omp/agent/guidance/tooling.md";
      toolingAdapter = ./omp/agent/guidance/tooling.md;
      documentsTarget = ".omp/agent/guidance/documents.md";
    };
    claude = mkHost {
      name = "claude";
      startupTarget = ".claude/CLAUDE.md";
      startupAdapter = claudeAdapter;
      toolingTarget = ".claude/guidance/tooling.md";
      toolingAdapter = ../claude/tooling.md;
      documentsTarget = ".claude/guidance/documents.md";
      contract = false;
      reportingSection = ../claude/reporting.md;
      writingSection = ../claude/writing.md;
      extras = {
        ".claude/routing.md" = claudeRouting;
      };
    };
    # Antigravity Desktop and agy share this global rules file. It points at
    # the general host's guidance, so only the startup file is new.
    antigravity =
      let
        host = mkHost {
          name = "antigravity";
          startupTarget = ".gemini/config/AGENTS.md";
          startupAdapter = ./AGENTS.md;
          toolingTarget = ".config/agent-guidance/tooling.md";
          documentsTarget = ".config/agent-guidance/documents.md";
          planning = true;
        };
      in
      host // { guides = [ host.startup ]; };
  };
  targets = lib.concatLists (lib.mapAttrsToList
    (_: host: map (guide: guide.target) host.guides)
    hosts);
in
{
  inherit hosts targets;
  files = builtins.listToAttrs (lib.concatLists (lib.mapAttrsToList
    (_: host: map (guide: lib.nameValuePair guide.target guide.source) host.guides)
    hosts));
}
