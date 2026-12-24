{ lib, pkgs, startupSections ? [ ], toolingSections ? [ ] }:

let
  renderAgentGuide = parts: lib.concatStringsSep "\n\n"
    (map (path: lib.removeSuffix "\n" (builtins.readFile path)) parts) + "\n";
  shared = {
    contract = ./shared/contract.md;
    planning = ./shared/planning.md;
    tooling = ./shared/tool.md;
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

      - **Develop**: Read `~/${toolingTarget}` for shell, env, VCS, hooks, subagent waves, JJ workspaces.
      - **Languages**: Read `${languagesDir}/typescript.md`, python.md, go.md, rust.md, zig.md, c.md (TypeScript, Python, Go, Rust, Zig, C).
    '' + lib.optionalString (documentsTarget != null) ''
      - **Documents**: Read `~/${documentsTarget}` for issues, specs, PRDs, ADRs, `GLOSSARY.md`.
    '');
  languageNames = [ "typescript" "python" "go" "rust" "zig" "c" ];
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
          tooling = mkGuide "${name}-tool.md" toolingTarget toolingAdapter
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
  hosts = {
    general = mkHost {
      name = "general";
      startupTarget = ".config/agent-guidance/AGENTS.md";
      startupAdapter = ./AGENTS.md;
      toolingTarget = ".config/agent-guidance/tool.md";
      documentsTarget = ".config/agent-guidance/documents.md";
    };
    codex = mkHost {
      name = "codex";
      startupTarget = ".codex/AGENTS.md";
      startupAdapter = ./codex/AGENTS.md;
      toolingTarget = ".codex/guidance/tool.md";
      toolingAdapter = ./codex/guidance/tool.md;
      documentsTarget = ".codex/guidance/documents.md";
      extras.".codex/guidance/setup.md" = ./codex/guidance/setup.md;
    };
    omp = mkHost {
      name = "omp";
      startupTarget = ".omp/agent/AGENTS.md";
      startupAdapter = ./omp/agent/AGENTS.md;
      toolingTarget = ".omp/agent/guidance/tool.md";
      toolingAdapter = ./omp/agent/guidance/tool.md;
      documentsTarget = ".omp/agent/guidance/documents.md";
    };
    claude = mkHost {
      name = "claude";
      startupTarget = ".claude/CLAUDE.md";
      startupAdapter = ../claude/adapter.md;
      toolingTarget = ".claude/guidance/tool.md";
      toolingAdapter = ../claude/tool.md;
      documentsTarget = ".claude/guidance/documents.md";
      contract = false;
      reportingSection = ../claude/reporting.md;
      writingSection = ../claude/writing.md;
      extras = {
        ".claude/router.md" = ../claude/router.md;
      };
    };
    # Antigravity Desktop and agy share this global rules file. It points at
    # the general host's guidance, so only the startup file is new.
    antigravity =
      let
        host = mkHost {
          name = "antigravity";
          startupTarget = ".gemini/config/AGENTS.md";
          startupAdapter = ../antigravity/adapter.md;
          toolingTarget = ".config/agent-guidance/tool.md";
          documentsTarget = ".config/agent-guidance/documents.md";
          planning = true;
        };
      in
      host // { guides = [ host.startup ]; };
    pi =
      let
        host = mkHost {
          name = "pi";
          startupTarget = ".pi/agent/AGENTS.md";
          startupAdapter = ./pi/AGENTS.md;
          toolingTarget = ".config/agent-guidance/tool.md";
          documentsTarget = ".config/agent-guidance/documents.md";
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
