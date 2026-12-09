{ lib, pkgs, startupSections ? [ ], developmentSections ? [ ] }:

let
  renderAgentGuide = parts: lib.concatStringsSep "\n\n"
    (map (path: lib.removeSuffix "\n" (builtins.readFile path)) parts) + "\n";
  shared = {
    contract = ./shared/contract.md;
    planning = ./shared/planning.md;
    development = ./shared/development.md;
    machine = ./shared/machine.md;
    reporting = ./shared/reporting.md;
    quality = ./shared/quality.md;
    writing = ./shared/writing.md;
    documents = ./shared/documents.md;
    search = ./shared/search.md;
  };
  guidesSection = name: { developmentTarget, documentsTarget }:
    let
      languagesDir = "~/${builtins.dirOf developmentTarget}/languages";
    in
    builtins.toFile "${name}-guides.md" (''
      ## Guides

      - **Develop**: Before choosing a shell command, adding an environment variable, using version control, or setting up Git hooks, read `~/${developmentTarget}`.
      - **Languages**: Before writing or running TypeScript, Python, Go, Rust, or Zig, read that language's file: `${languagesDir}/typescript.md`, `python.md`, `go.md`, `rust.md`, or `zig.md`.
    '' + lib.optionalString (documentsTarget != null) ''
      - **Documents**: Before writing an issue, specification, PRD, analysis, ADR, or GLOSSARY.md, read `~/${documentsTarget}`.
    '' + ''
      - **Workspaces**: Before creating a Git worktree or JJ workspace, or landing a subagent's checkout, read Parallel checkouts in `~/${developmentTarget}`.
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
    , developmentTarget
    , developmentAdapter ? null
    , documentsTarget ? null
    , extras ? { }
    , planning ? false
    , contract ? true
    }:
    let
      extraGuides = lib.mapAttrsToList
        (target: source: { inherit target source; content = builtins.readFile source; })
        extras;
      host =
        {
          startup = mkGuide "${name}-agents.md" startupTarget startupAdapter ([
            (guidesSection name { inherit developmentTarget documentsTarget; })
          ] ++ lib.optionals contract [
            shared.search
            shared.contract
          ] ++ [
            shared.reporting
          ] ++ lib.optional planning shared.planning
          ++ lib.optional contract shared.quality ++ [
            shared.writing
          ] ++ startupSections);
          development = mkGuide "${name}-development.md" developmentTarget developmentAdapter
            ([ shared.development shared.machine ] ++ developmentSections);
          languages = lib.genAttrs languageNames (languageGuide (builtins.dirOf developmentTarget));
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
      guides = [ host.startup host.development ]
      ++ lib.attrValues host.languages
      ++ lib.optionals (host ? documents) [ host.documents ]
      ++ extraGuides;
      extras = extraGuides;
    };
  hosts = {
    general = mkHost {
      name = "general";
      startupTarget = "AGENTS.md";
      startupAdapter = ./AGENTS.md;
      developmentTarget = ".config/agent-guidance/development.md";
      documentsTarget = ".config/agent-guidance/documents.md";
    };
    codex = mkHost {
      name = "codex";
      startupTarget = ".codex/AGENTS.md";
      startupAdapter = ./codex/AGENTS.md;
      developmentTarget = ".codex/guidance/development.md";
      developmentAdapter = ./codex/guidance/development.md;
      documentsTarget = ".codex/guidance/documents.md";
      extras.".codex/guidance/setup.md" = ./codex/guidance/setup.md;
    };
    omp = mkHost {
      name = "omp";
      startupTarget = ".omp/agent/AGENTS.md";
      startupAdapter = ./omp/agent/AGENTS.md;
      developmentTarget = ".omp/agent/guidance/development.md";
      developmentAdapter = ./omp/agent/guidance/development.md;
      documentsTarget = ".omp/agent/guidance/documents.md";
    };
    claude = mkHost {
      name = "claude";
      startupTarget = ".claude/CLAUDE.md";
      startupAdapter = ../claude/claude-adapter.md;
      developmentTarget = ".claude/guidance/development.md";
      developmentAdapter = ../claude/development.md;
      documentsTarget = ".claude/guidance/documents.md";
      contract = false;
      extras = {
        ".claude/routing.md" = ../claude/routing.md;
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
          developmentTarget = ".config/agent-guidance/development.md";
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
