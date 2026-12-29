{ pkgs, lib, ... }:

let
  docLockGuide = ../../modules/home/doc-lock/guide.md;
  guideHosts = startupSections: workspaceGuide: (import ../../modules/home/agent-instructions/guides.nix {
    inherit lib pkgs startupSections;
    toolingSections = [ workspaceGuide ];
  }).hosts;
  hosts = guideHosts [ docLockGuide ] ../../modules/home/workspace-backend/guide-worktrunk.md;
  dojjoHosts = guideHosts [ docLockGuide ] ../../modules/home/workspace-backend/guide-dojjo.md;
  unlockedHosts = guideHosts [ ] ../../modules/home/workspace-backend/guide-worktrunk.md;
  # Each backend's guide names only its own isolation commands.
  workspaceGuideFits = backendHosts: required: forbidden:
    lib.all
      (host:
        lib.all (text: lib.hasInfix text host.tooling.content) required
        && lib.all (text: !(lib.hasInfix text host.tooling.content)) forbidden)
      (lib.attrValues backendHosts);
  hasWord = word: text:
    lib.any
      (line:
        builtins.match ".*(^|[^A-Za-z0-9_])${word}($|[^A-Za-z0-9_]).*" line != null)
      (lib.splitString "\n" text);
  contentForHost = host:
    lib.concatStringsSep "\n" (map (guide: guide.content) ([
      host.startup
      host.tooling
    ] ++ lib.attrValues host.languages));
  count = marker: text: builtins.length (lib.splitString marker text) - 1;
  requiredSections = [
    "## Working contract"
    "## Completion"
    "## What I need from you"
    "## Command routing"
    "## Code search"
    "## Python"
    "## Go"
    "## Rust"
    "## Zig"
    "## C\n"
    "## Version control"
    "## Git hooks"
    "## Parallel checkouts"
    "## Code quality"
    "## Current-state integrity"
    "## Writing"
    "## Docs lock"
  ];
  onceSections = [
    "## Working contract"
    "## Code quality"
    "## Current-state integrity"
    "## Command routing"
    "## Parallel checkouts"
    "## Docs lock"
    "## JavaScript and TypeScript"
    "## Python"
    "## Go"
    "## Rust"
    "## Zig"
    "## C\n"
  ];
  # The adapter line that links documents.md must name ADRs, or an
  # agent writing one never loads the ADR rules.
  documentsTriggerNamesAdr = host:
    lib.any
      (line: lib.hasInfix "~/${host.documents.target}" line && lib.hasInfix "ADR" line)
      (lib.splitString "\n" host.startup.content);
  # The adapter line that links tool.md must name JJ workspaces, or
  # an agent reaches for a Git worktree before it loads Parallel checkouts.
  workspacesTriggerNamesJj = host:
    lib.any
      (line: lib.hasInfix "~/${host.tooling.target}" line && lib.hasInfix "JJ workspace" line)
      (lib.splitString "\n" host.startup.content);
  # The adapter line that links the language files must name each language,
  # or an agent writing Go never connects its task to go.md.
  languagesTriggerNamesEach = host:
    lib.any
      (line:
        lib.hasInfix "~/${host.languages.typescript.target}" line
        && lib.all (language: lib.hasInfix "${language}.md" line) (lib.attrNames host.languages)
        && lib.all (name: lib.hasInfix name line) [ "TypeScript" "Python" "Go" "Rust" "Zig" "C" ])
      (lib.splitString "\n" host.startup.content);
  bannedTerms = [ "gemini" "deepwiki" "mgrep" "deep-research" "chezmoi" "dust" ];
  requiredTools = [ "bfd" "bgrep" "bdu" "bjq" "bawk" "blsd" "bat" "eza" "procs" "btm" "ax" "delta" "hyperfine" ];
  noModelCache = text: lib.all (term: !(lib.hasInfix term text)) [
    "gpt-"
    "Gemini"
    "Astra"
    "Sol"
    "Terra"
    "Luna"
  ];
  contractSections = [
    "## Working contract"
    "## Completion"
    "## Code quality"
    "## Current-state integrity"
  ];
  sectionsFor = name: sections:
    if name == "claude"
    then lib.subtractLists contractSections sections
    else sections;
  contractHosts = lib.attrValues (removeAttrs hosts [ "claude" ]);
  checkHost = name: host:
    let
      content = contentForHost host;
      links = builtins.filter
        (guide: guide.target != host.startup.target
          && !(builtins.elem guide (lib.attrValues host.languages))
          && !(builtins.elem guide host.extras))
        host.guides;
      tools = requiredTools;
    in
    assert lib.all (section: lib.hasInfix section content) (sectionsFor name requiredSections);
    assert lib.all (section: count section content == 1) (sectionsFor name onceSections);
    assert lib.all
      (term: !(lib.hasInfix (lib.toLower term) (lib.toLower content)))
      bannedTerms;
    assert noModelCache content;
    assert lib.all (tool: hasWord tool content) tools;
    # The fff search tools are callable only under their full names, so the
    # guides name them that way and the bare word never appears.
    assert name != "claude" || lib.hasInfix "mcp__fff__" content;
    assert lib.all
      (guide: lib.hasInfix "~/${guide.target}" host.startup.content)
      links;
    true;
  hostChecks = lib.mapAttrsToList checkHost hosts;
in
assert !(hasWord "bat" "batch");
assert lib.all (passed: passed) hostChecks;
assert workspaceGuideFits hosts [ "wt switch --create" ] [ "djo" ];
assert workspaceGuideFits dojjoHosts
  [ "djo switch --create" "jj workspace forget" "never a Git worktree" ]
  [ "wt switch" "wt remove" ];
assert lib.hasInfix "The document is done when" hosts.claude.documents.content;
assert lib.hasInfix "## ADRs and domain documents" hosts.claude.documents.content;
assert lib.all
  (host:
  !(lib.hasInfix "## Plain English" host.startup.content)
    && !(lib.hasInfix "ste80" (contentForHost host)))
  (lib.attrValues hosts);
assert lib.all
  (host: lib.hasInfix "the `prompt-coach` skill" host.startup.content
    && !(lib.hasInfix "archify" host.startup.content)
    && !(lib.hasInfix "skills/prompt-coach" host.startup.content))
  (lib.attrValues hosts);
assert lib.all
  (host: count "## Guides" host.startup.content == 1
    && count "**Develop**" host.startup.content == 1
    && lib.hasInfix "## Filesystem and Nix lookups" host.tooling.content)
  (lib.attrValues hosts);
assert lib.all
  (host: count "## Search rules" host.startup.content == 1
    && count "**Code Mode**" host.startup.content == 1
    && count "**Trust**" host.startup.content == 1)
  contractHosts;
assert lib.all (section: !(lib.hasInfix section hosts.claude.startup.content)) contractSections;
assert lib.all
  (adapter: lib.all (label: !(lib.hasInfix label (builtins.readFile adapter)))
    [ "**Develop**" "**Languages**" "**Documents**" "**Workspaces**" "**Trust**" "**Coverage**" ])
  [
    ../../modules/home/agent-instructions/AGENTS.md
    ../../modules/home/agent-instructions/codex/AGENTS.md
    ../../modules/home/agent-instructions/omp/agent/AGENTS.md
    ../../modules/home/claude/adapter.md
  ];
assert hosts.antigravity.startup.target == ".gemini/config/AGENTS.md";
assert lib.all (name: lib.hasInfix name hosts.antigravity.startup.content)
  [ "mcp_fff_multi_grep" "mcp_codedb_codedb_context" "mcp_vesalius_usages" "Edits" ];
assert lib.all (name: !(lib.hasInfix "mcp_fff_multi_grep" hosts.${name}.startup.content))
  (builtins.filter (name: name != "antigravity") (builtins.attrNames hosts));
assert hosts.general.startup.target == ".config/agent-guidance/AGENTS.md";
assert lib.hasInfix "## Planning" hosts.antigravity.startup.content;
assert lib.all (name: !(lib.hasInfix "## Planning" hosts.${name}.startup.content))
  (builtins.filter (name: name != "antigravity") (builtins.attrNames hosts));
assert lib.all
  (host: count "**Inputs**" host.startup.content == 1
    && count "**Left out**" host.startup.content == 1)
  contractHosts;
assert lib.all documentsTriggerNamesAdr
  (builtins.filter (host: host ? documents) (lib.attrValues hosts));
assert lib.all workspacesTriggerNamesJj (lib.attrValues hosts ++ lib.attrValues dojjoHosts);
assert lib.all languagesTriggerNamesEach (lib.attrValues hosts);
assert lib.all
  (name: hosts.${name}.startup.content
    == unlockedHosts.${name}.startup.content + "\n" + builtins.readFile docLockGuide)
  (builtins.attrNames hosts);
assert lib.all
  (host: lib.any
    (line: lib.hasInfix "~/${host.tooling.target}" line && lib.hasInfix "subagent waves" line)
    (lib.splitString "\n" host.startup.content))
  (lib.attrValues hosts);
assert lib.all
  (host:
  let content = contentForHost host; in
  lib.all (cmd: lib.hasInfix cmd content) [
    "swarm-run cmd"
    "swarm-run recon"
    "swarm-run gate"
    "agent-checkout land"
  ])
  (lib.attrValues hosts);
assert count "swarm-run recon" hosts.antigravity.startup.content == 1;
assert lib.all (route: !(lib.hasInfix route hosts.claude.startup.content)) [
  "file(path).slice"
  "edit(path, [["
  "tools.mcp__fff__"
  "vesalius outline"
  "codedb DIR"
  "swarm-run"
];
assert lib.all (pointer: lib.hasInfix pointer hosts.claude.startup.content) [
  "~/.claude/router.md"
  "the `fast-orchestration` skill"
  "If your tool list has `wrap_up`"
];
assert !(lib.hasInfix "in `eval` (Bun/JS or Python)" hosts.claude.tooling.content);
assert lib.hasInfix "- **REPL**:" hosts.claude.tooling.content;
assert lib.hasInfix "- **Eval**:" hosts.omp.tooling.content;
pkgs.runCommand "unit-agent-guides" { } ''
  touch $out
''
