{ config, inputs, lib, pkgs, ... }:

let
  inherit (config.martin.agentSurface) skillTargetDirs;
  cfg = config.martin.agentSurface;

  # Another skill tool writes real directories into ~/.skillshub, so these
  # hosts stay out of skillTargetDirs: the name-based sweeps would delete them.
  # Home Manager still retires the links it placed.
  hostDirs = skillTargetDirs // {
    skillshub = ".skillshub";
    omp = ".omp/agent/managed-skills";
    omp-skills = ".omp/agent/skills";
    pack-design-claude = ".local/share/skill-packs/design/claude";
    pack-design-agents = ".local/share/skill-packs/design/agents";
    pack-motion-claude = ".local/share/skill-packs/motion/claude";
    pack-motion-agents = ".local/share/skill-packs/motion/agents";
    pack-mobile-claude = ".local/share/skill-packs/mobile/claude";
    pack-mobile-agents = ".local/share/skill-packs/mobile/agents";
    pack-convex-agents = ".local/share/skill-packs/convex/agents";
    pack-web-claude = ".local/share/skill-packs/web/claude";
    pack-web-agents = ".local/share/skill-packs/web/agents";
    pack-antithesis-claude = ".local/share/skill-packs/antithesis/claude";
    pack-antithesis-agents = ".local/share/skill-packs/antithesis/agents";
    pack-feishu-claude = ".local/share/skill-packs/feishu/claude";
    pack-feishu-agents = ".local/share/skill-packs/feishu/agents";
    pack-drafts-claude = ".local/share/skill-packs/drafts/claude";
    pack-drafts-agents = ".local/share/skill-packs/drafts/agents";
    pack-writing-claude = ".local/share/skill-packs/writing/claude";
    pack-writing-agents = ".local/share/skill-packs/writing/agents";
    pack-macos-claude = ".local/share/skill-packs/macos/claude";
    pack-macos-agents = ".local/share/skill-packs/macos/agents";
  };

  audiences = {
    # Droid scans both ~/.factory/skills and ~/.agents/skills and flags
    # duplicate names, so pickers skip factory.
    pickers = lib.attrNames (removeAttrs skillTargetDirs [ "factory" ]);
    pickers-outside-claude = lib.attrNames (removeAttrs skillTargetDirs [ "factory" "claude" ]);
    everywhere = [ "agents" "claude" "codex" "gemini" "skillshub" "omp" ];
    outside-claude = [ "agents" "gemini" "omp" ];
    codex-family = [ "agents" "codex" "gemini" ];
    pack-design = [ "pack-design-claude" "pack-design-agents" ];
    pack-motion = [ "pack-motion-claude" "pack-motion-agents" ];
    pack-mobile = [ "pack-mobile-claude" "pack-mobile-agents" ];
    pack-convex = [ "pack-convex-agents" ];
    pack-web = [ "pack-web-claude" "pack-web-agents" ];
    pack-antithesis = [ "pack-antithesis-claude" "pack-antithesis-agents" ];
    pack-feishu = [ "pack-feishu-claude" "pack-feishu-agents" ];
    pack-drafts = [ "pack-drafts-claude" "pack-drafts-agents" ];
    pack-writing = [ "pack-writing-claude" "pack-writing-agents" ];
    pack-macos = [ "pack-macos-claude" "pack-macos-agents" ];
  };

  hostsOf = id: audience:
    let
      names =
        if builtins.isString audience
        then audiences.${audience} or (throw "skill ${id}: unknown audience '${audience}'")
        else audience;
    in
    map (host: lib.throwIfNot (hostDirs ? ${host}) "skill ${id}: unknown host '${host}'" host) names;

  skillRoots = [ ./skills/user ./skills/project ];
  pinned = import ./skill-bundle/pinned.nix { inherit inputs lib; };
  skillSource = id:
    let
      candidates = map (root: root + "/${id}") skillRoots ++ lib.optional (pinned ? ${id}) pinned.${id};
      matches = lib.filter builtins.pathExists candidates;
    in
    lib.throwIf (builtins.length matches != 1)
      "skill '${id}' needs exactly one local or pinned source (found ${toString (builtins.length matches)})"
      (builtins.head matches);
  skillHosts = import ./skills/hosts.nix;
  placedAudienceIds = removeAttrs skillHosts [ "hosts" ];
  placedIds = lib.concatLists (lib.attrValues placedAudienceIds) ++ lib.attrNames skillHosts.hosts;
  duplicateIds = lib.filter (id: lib.count (x: x == id) placedIds > 1) (lib.unique placedIds);
  placedSkills =
    lib.throwIf (duplicateIds != [ ]) "skills/hosts.nix lists ${toString duplicateIds} more than once"
      (lib.concatMapAttrs
        (audience: ids: lib.genAttrs ids (id: { source = skillSource id; inherit audience; }))
        placedAudienceIds
      // lib.mapAttrs (id: hosts: { source = skillSource id; audience = hosts; }) skillHosts.hosts);

  dietSpecs = {
    jj = { description = "Jujutsu VCS workflows, hunk curation, jj pr landing, and Git mapping in .jj repos."; };
    browser-checks = { description = "Route UI browser checks across project scripts, agent-browser, and Playwright."; };
    setup-ts-deep-modules = {
      description = "Wire dependency-cruiser so TypeScript packages enforce deep module boundaries.";
      claudeSlashOnly = true;
    };

    annotated-screenshot = {
      description = "Capture CDP screenshots with DOM callouts and attach to a GitHub issue or PR.";
      claudeSlashOnly = true;
    };
    eli5 = {
      description = "Explain a topic simply with pictures and plain words (/eli5).";
      claudeSlashOnly = true;
    };
    fast-orchestration = {
      description = "Batch checks, sharded DAGs, and subagent waves via swarm-run and agent-checkout.";
    };
    installer = {
      description = "Audit and run remote shell installers through ax and bashka without curl.";
      claudeSlashOnly = true;
    };
    lint-baseline = {
      description = "Install and fixture-prove the layered oxlint baseline for TypeScript and React.";
      claudeSlashOnly = true;
    };
    prompt-coach = { description = "Coach recurring thinking gaps behind weak prompts and track progress with recall."; };
    qa = {
      description = "Run a conversational QA session and file GitHub issues in repo domain terms.";
      claudeSlashOnly = true;
    };
    request-refactor-plan = {
      description = "Interview the user to plan an incremental refactor and file a GitHub issue.";
      claudeSlashOnly = true;
    };
    review-diagrams = {
      description = "Draw evidence-checked Mermaid diagrams of code flows, state machines, and diffs.";
      claudeSlashOnly = true;
    };
    show-me = { description = "Explain the current topic visually with concise diagrams, trees, diffs, or HTML."; };
    term-radar = {
      description = "Append an established term of art when a known concept is described plainly.";
      claudeSlashOnly = true;
    };
    verified-architecture-review = {
      description = "Gate architecture deepening candidates against measured code premises.";
      claudeSlashOnly = true;
    };

    clean = {
      description = "Polish your own diff before a PR handoff or when asked to clean up code.";
      claudeSlashOnly = true;
    };
    drafts-ledger = { description = "Digest, search, export, or append Agile Tortoise Drafts captures via drafts-ledger."; };
    manage-taskboard = { description = "Manage Codex Taskboard issues, status sync, and comments using taskctl."; };
    seeded-landing-direction = { description = "Derive and build landing-page creative directions from a random seed string."; };
    simplify = { description = "Simplify a working diff across reuse, clarity, efficiency, and altitude."; };
    surge = {
      description = "Operate, inspect, benchmark, and mutate macOS Surge policies via surge-cli.";
      claudeSlashOnly = true;
    };
    write-swift = { description = "Write, review, and migrate modern Swift 6 code, concurrency, ARC, and tests."; };

    ast-grep-boundary-checker = { description = "Enforce package boundaries and AST lint rules via ast-grep and OMP LSP."; };
    bun-native-boundary-checker = { description = "Zero-dependency package boundary and circular-import checker for Bun TS repos."; };
    chronicle = { description = "Inspect user screen and recent history to resolve app, doc, or error context."; };
    loop-me = { description = "Grill me about specs for workflows to build within this workspace."; };
    obsidian-vault = { description = "Search, create, and organize Obsidian vault notes with wikilinks and indexes."; };
    omp-completion-and-advisor = { description = "Treat advisor blockers as binding, escalate off Flash, and prove bulk completion."; };
    qmd = { description = "Bootstrap QMD search from qmd CLI to query notes, wikis, and local markdown."; };
    skill-creator = { description = "Create, optimize, and benchmark agent skills and description triggering evals."; };
    spec-gap-analysis = { description = "Map a spec/PRD against code to produce GLOSSARY.md gap tables and ADRs."; };
    varlock-setup = { description = "Set up Varlock .env.schema validation, typegen, and leak scans in Bun/Vite/WXT."; };

    apple-design = { description = "Apple-style web UI design: fluid gestures, springs, sheets, and reduced motion."; };
    break-ui = { description = "Stress-test UI components with worst-case data and report each layout break."; };
    emil-design-eng = { description = "Apply Emil Kowalski UI polish, component ergonomics, and motion craft."; };
    emil-prototype = { description = "Build divergent UI variants behind a live visual picker to compare and promote."; };
    emil-unslop-code = { description = "Strip AI code tells like narrated comments, catch theater, casts, and dead code."; };
    emil-unslop-writing = { description = "Strip AI prose tells, puffery, and formulaic phrasing from docs, copy, and notes."; };
    make-interfaces-feel-better = { description = "Polish UI hover states, shadows, borders, alignment, typography, and icons."; };

    animate = { description = "Design and build web animations: purpose, properties, curves, and exits."; };
    find-animation-opportunities = { description = "Audit UI read-only to propose useful animations and reject noisy motion."; };
    improve-animations = { description = "Audit existing codebase motion read-only and plan prioritized animation fixes."; };
    review-animations = { description = "Review animation and motion code against a strict design-engineering bar."; };

    animate-expo = { description = "Build React Native and Expo animations with Reanimated, Gestures, and Haptics."; };
    mobile-native = { description = "Make mobile web and PWAs feel native across touch, viewport, taps, and safe-area."; };

    design = { description = "Design and build reactive, type-safe Convex schemas, functions, auth, and agents."; };

    antithesis-agent-browser = { description = "Authenticate agent-browser and read Antithesis triage, runs, logs, and causality."; };
    antithesis-debug = { description = "Interactively debug an Antithesis test run in the multiverse debugger (MVD)."; };
    antithesis-documentation = { description = "Query Antithesis docs via snouty docs CLI or direct markdown doc pages."; };
    antithesis-launch = { description = "Build Compose config, run snouty validate, and launch an Antithesis test run."; };
    antithesis-query-logs = { description = "Search Antithesis run timelines to correlate events, faults, and failures."; };
    antithesis-research = { description = "Analyze a codebase to map failure-prone areas and testable Antithesis properties."; };
    antithesis-setup = { description = "Scaffold an Antithesis docker-compose harness, Dockerfiles, and build setup."; };
    antithesis-setup-k8s = { description = "Scaffold minimal Antithesis Kubernetes manifests and verify with snouty validate."; };
    antithesis-skills-feedback = { description = "Prepare a pre-filled GitHub issue URL for Antithesis skill bug reports/feedback."; };
    antithesis-triage = { description = "Triage Antithesis run reports, failed assertions, logs, findings, and metadata."; };
    antithesis-workload = { description = "Implement Antithesis workloads from property catalogs using SDK assertions."; };

    aily-runon-splitting = { description = "Split long run-on prose into numbered clause blocks for aily readability scoring."; };
    carbone-studio-template-audit = { description = "Audit and reconcile Carbone Studio template IDs and hashes with Feishu Bitable."; };
    feishu-docx-markdown-importer = { description = "Upload local Markdown docs and images into Feishu Cloud Docs and Wiki spaces."; };
    feishu-sop-mermaid-table-extraction = { description = "Convert Feishu SOP screenshots into Markdown tables and verified Mermaid graphs."; };
    gemini-vision-fidelity-reviewer = { description = "Review PDF vs Feishu Aily Markdown fidelity using Gemini Vision."; };
    ground-truth-audit = { description = "Audit bulk extraction output by judging rendered source units beside artefacts."; };
    lark-cli-setup = { description = "Install, configure, and query Lark/Feishu Wiki and Docs via @larksuite/cli."; };
    specfit-pdf-extractor = { description = "Extract SOP PDFs into spec-fit Markdown, JSON, and Feishu Aily/Docx assets."; };

    drafts-automation-golden-rule = { description = "Hard size limits, disk offloading, and JXA batch rules to keep Drafts CloudKit safe."; };
    drafts-batch-classification-and-tagging = { description = "Classify, tag, and triage Drafts items on macOS via JXA batch ops and rules."; };
    drafts-cloudkit-sync-diagnosis = { description = "Diagnose and fix macOS Drafts CloudKit sync stalls from >1MB CKRecord entries."; };
    drafts-jxa-batch-ops = { description = "Bulk-mutate Drafts items (archive, tag, flag, rewrite) via JXA batch ops."; };
    drafts-ledger-audit-pipeline = { description = "Run multi-month drafts-ledger digests with source audits and >50KB MCP writes."; };
    drafts-youtube-key-abstracts = { description = "Classify and abstract YouTube links saved in Drafts with IDs, genre, and ideas."; };
    macos-drafts-query-and-sync = { description = "Drafts SQLite/CoreData internals, timestamps, ZFOLDERs, and non-blocking URLs."; };

    edit-article = { description = "Restructure sections, clarify ideas, and tighten prose in an article draft."; };
    ste80 = { description = "Write or rewrite technical docs toward ASD-STE100 Simplified Technical English."; };
    writing-beats = { description = "Assemble raw material into beats, grounding each term before leaning on it."; };
    writing-fragments = { description = "Writing, explore: mine raw fragments, no structure yet."; };
    writing-shape = { description = "Writing, exploit: shape raw material into an article, paragraph by paragraph."; };

    animation-vocabulary = { description = "Reverse-lookup glossary matching motion descriptions to exact animation terms."; };
    ask-sonner = { description = "Guide to Sonner React toasts: Toaster setup, styling, theming, and modal fixes."; };
    oklch-color-conversion = { description = "Convert colors between OKLCH, CSS, and Three.js with 100% sRGB pixel identity."; };
    pick-ui-library = { description = "Pick curated frontend libraries for UI, charts, tables, forms, DnD, and state."; };
    plasmo-mermaid-bundling = { description = "Bundle Mermaid.js in Plasmo/Parcel Chrome extensions without dynamic chunk 404s."; };
    procedural-ascii-canvas-shaders = { description = "Build zero-dependency procedural ASCII Canvas 2D shaders with 15fps throttling."; };
    react-vite-singlefile-html = { description = "Bundle a React + Vite app into one self-contained HTML file with inline assets."; };
    shadcn-cn-migration = { description = "Migrate Tailwind/shadcn projects from tailwind-merge/clsx to compiled cn@0.2.x."; };
    stylex-wxt-vite-integration = { description = "Configure StyleX in WXT/Vite browser extensions with CSS injection and tests."; };
    tailwind-to-stylex = { description = "Migrate Tailwind CSS to StyleX and verify computed-style and pixel parity."; };
    unicorn-studio-scene-cloning = { description = "Extract, configure, and mount Unicorn Studio WebGL scenes in React/TanStack."; };

    clashmi-to-surge-profile = { description = "Convert Clash Mi node configs on macOS to Surge profiles and SOCKS5 bridges."; };
    compiled-regex-flags-gotcha = { description = "Avoid passing re.M/re.S flags to compiled Python regex methods (pos/endpos)."; };
    floodlight-ci-diagnosis = { description = "Diagnose Floodlight/SPM CI failures, Periphery index mismatches, and flakiness."; };
    land-autoresearch-work-to-main = { description = "Land issue-scoped changes from autoresearch branch onto main in xediadownloader."; };
    macos-app-bundle-size-optimization = { description = "Shrink macOS .app/.dmg sizes via symbol stripping, icns, and ULMO compression."; };
    macos-app-visual-qa = { description = "E2E visual QA for macOS apps via AppleScript, screencapture, and design specs."; };
    macos-drag-drop-permission-onboarding = { description = "Build macOS TCC permission drag-and-drop onboarding via floating HUD and polling."; };
    macos-rust-dyld-linkedit-fix = { description = "Fix misaligned LINKEDIT string pool dyld dlopen errors in Rust on Darwin 27+."; };
    macos-swift-xcode-build = { description = "Build and test Swift SPM packages when macOS CLT SDK mismatches Xcode toolchain."; };
    nix-config-zsh-key-plane = { description = "Add or edit a zsh ZLE key plane / fzf picker binding in nix-config."; };
    pi-keybinding-conflict-resolution = { description = "Resolve Pi extension shortcut conflicts and keybindings.json overrides."; };
    portless-dev-server = { description = "Configure Portless HTTPS .localhost dev servers for Vite, Next.js, and Bun."; };
    qmd-nix-darwin-setup = { description = "Configure @tobilu/qmd SQLite extension loading on Nix-Darwin without Homebrew."; };
    remctl-macos-reminders = { description = "Use, diagnose, and maintain remctl Apple Reminders CLI and Swift bridges."; };
    surge-proxy-benchmark = { description = "Benchmark Surge proxy nodes, pure destination latencies, and AI/web access."; };
    yt-takeout-pipeline = { description = "Parse Google Takeout YouTube history/playlists into a dataset and dashboard."; };
  };

  unknownDietIds = builtins.filter
    (id: !(placedSkills ? ${id}) && !(builtins.pathExists (./skills + "/${id}/SKILL.md")))
    (builtins.attrNames dietSpecs);
  invalidDietSpecs = lib.filterAttrs
    (_: spec:
      !(spec ? description)
      || spec.description == ""
      || builtins.stringLength spec.description > 85
      || lib.hasInfix "\"" spec.description
      || lib.hasInfix "\\" spec.description
      || lib.hasInfix "\n" spec.description)
    dietSpecs;
  dietChecked =
    lib.throwIf (unknownDietIds != [ ])
      "skill-placement: dietSpecs names unknown local skills: ${toString unknownDietIds}"
      (lib.throwIf (invalidDietSpecs != { })
        "skill-placement: invalid dietSpecs entries (>85 chars or invalid chars): ${toString (builtins.attrNames invalidDietSpecs)}"
        true);

  rewriteDietSkillMd = { id, raw, description, addDmi, stripDmi }:
    let
      parts = lib.splitString "\n---\n" (lib.removePrefix "---\n" raw);
      hasFm = lib.hasPrefix "---\n" raw && builtins.length parts >= 2;
      fmLines = lib.splitString "\n" (builtins.head parts);
      body = lib.concatStringsSep "\n---\n" (builtins.tail parts);
      folded = builtins.foldl'
        (acc: line:
          if lib.hasPrefix "description:" line then
            {
              skippingDesc = true;
              sawDesc = true;
              lines = acc.lines ++ [ ''description: "${description}"'' ];
            }
          else if acc.skippingDesc && (line == "" || lib.hasPrefix " " line || lib.hasPrefix "\t" line) then
            acc
          else if (addDmi || stripDmi) && lib.hasPrefix "disable-model-invocation:" (lib.trim line) then
            {
              skippingDesc = false;
              inherit (acc) sawDesc lines;
            }
          else
            {
              skippingDesc = false;
              inherit (acc) sawDesc;
              lines = acc.lines ++ [ line ];
            })
        { skippingDesc = false; sawDesc = false; lines = [ ]; }
        fmLines;
      finalFmLines = folded.lines ++ lib.optional addDmi "disable-model-invocation: true";
    in
    assert lib.assertMsg hasFm "skill-diet: ${id} SKILL.md missing standard YAML frontmatter";
    assert lib.assertMsg folded.sawDesc "skill-diet: ${id} SKILL.md missing description field";
    "---\n" + lib.concatStringsSep "\n" finalFmLines + "\n---\n" + body;

  hasClaudeOverlay = source: builtins.isPath source && builtins.pathExists (source + "/claude");
  claudeOverlayCopy = id: source: pkgs.runCommandLocal "agent-skill-${id}-claude" { } ''
    mkdir -p "$out"
    cp -R "${source}/." "$out/"
    find "$out" ! -type l -exec chmod u+w {} +
    rm -rf "$out/claude"
    cp -R "${source}/claude/." "$out/"
  '';
  needsStandardCopy = source:
    (source.passthru.hasDisableModelInvocation or false)
    || (
      builtins.isPath source
      && builtins.pathExists (source + "/SKILL.md")
      && lib.hasInfix "disable-model-invocation:" (builtins.readFile (source + "/SKILL.md"))
    );
  standardCopy = id: source: pkgs.runCommandLocal "agent-skill-${id}-standard" { } ''
    mkdir -p "$out"
    cp -R "${source}/." "$out/"
    find "$out" ! -type l -exec chmod u+w {} +
    rm -rf "$out/claude"
    if [ -f "$out/SKILL.md" ]; then
      sed -i '/^[[:space:]]*disable-model-invocation:[[:space:]]*true[[:space:]]*$/d' "$out/SKILL.md"
    fi
  '';
  pinnedOverrides = {
    antithesis-agent-browser = ''
      install -m 0444 ${./skill-bundle/antithesis/download-logs-from-url.sh} "$out/assets/download-logs-from-url.sh"
    '';
    antithesis-debug = ''
      install -m 0444 ${./skill-bundle/antithesis/download-mvd-log.sh} "$out/assets/download-mvd-log.sh"
    '';
    antithesis-query-logs = ''
      chmod -x "$out/assets/build-url.py"
    '';
    antithesis-setup = ''
      install -m 0444 ${./skill-bundle/antithesis/setup-complete.sh} "$out/assets/antithesis/setup-complete.sh"
    '';
    antithesis-setup-k8s = ''
      for ref in directory-init validate-local validate-snouty; do
        test -s "$out/references/$ref.md"
        echo >> "$out/references/$ref.md"
      done
    '';
    skill-creator = ''
      substituteInPlace "$out/references/schemas.md" --replace-fail claude-sonnet-4-20250514 claude-sonnet-5-6
      echo >> "$out/scripts/__init__.py"
      echo >> "$out/scripts/quick_validate.py"
    '';
  };
  resolveSkillSources = id: source:
    if (builtins.isPath source || pinned ? ${id}) && dietSpecs ? ${id} then
      let
        spec = dietSpecs.${id};
        claudeSlashOnly = spec.claudeSlashOnly or false;
        overlay = hasClaudeOverlay source;
        raw = builtins.readFile (source + "/SKILL.md");
        rawHasDmi = lib.hasInfix "disable-model-invocation:" raw;
        claudeDiffers = overlay || claudeSlashOnly || rawHasDmi;
        dietCopy = { drvName, useClaude }:
          let
            skillRaw =
              if useClaude && overlay && builtins.pathExists (source + "/claude/SKILL.md")
              then builtins.readFile (source + "/claude/SKILL.md")
              else raw;
            rewritten = rewriteDietSkillMd {
              inherit id;
              raw = skillRaw;
              inherit (spec) description;
              addDmi = useClaude && claudeSlashOnly;
              stripDmi = !useClaude;
            };
            skillFile = pkgs.writeText "SKILL.md" rewritten;
          in
          pkgs.runCommandLocal drvName { } ''
            mkdir -p "$out"
            cp -R "${source}/." "$out/"
            find "$out" ! -type l -exec chmod u+w {} +
            ${pinnedOverrides.${id} or ""}
            ${lib.optionalString (useClaude && overlay) ''
              cp -R "${source}/claude/." "$out/"
              find "$out" ! -type l -exec chmod u+w {} +
            ''}
            rm -rf "$out/claude"
            cp ${skillFile} "$out/SKILL.md"
            chmod 0444 "$out/SKILL.md"
          '';
      in
      if claudeDiffers then {
        claude = dietCopy { drvName = "agent-skill-${id}-claude"; useClaude = true; };
        standard = dietCopy { drvName = "agent-skill-${id}-standard"; useClaude = false; };
      } else
        let shared = dietCopy { drvName = "agent-skill-${id}"; useClaude = false; };
        in { claude = shared; standard = shared; }
    else {
      claude = if hasClaudeOverlay source then claudeOverlayCopy id source else source;
      standard = if hasClaudeOverlay source || needsStandardCopy source then standardCopy id source else source;
    };
  resolvedSkills = lib.mapAttrs (id: skill: resolveSkillSources id skill.source) cfg.skills;

  # Each agent sees only its confirmed folders. An unconfirmed folder's
  # skills count as absent for that agent.
  harnessReads = {
    claude = [ "claude" ];
    codex = [ "codex" "agents" ];
    droid = [ "factory" "agents" ];
    antigravity = [ "gemini" ];
    omp = [ "omp" "omp-skills" "agents" ];
    pi = [ "pi" ];
    opencode = [ "opencode" ];
    crush = [ "crush" ];
    cursor = [ "cursor" ];
    amp = [ "xdg-agents" ];
  };

  placed = lib.mapAttrs (id: skill: lib.genAttrs (hostsOf id skill.audience) (host: hostDirs.${host})) cfg.skills;

  bundleHosts = hostsOf "bundle" cfg.bundleSkills.audience;
  idsInHost = host:
    lib.attrNames (lib.filterAttrs (_: dirsByHost: dirsByHost ? ${host}) placed)
    ++ lib.optionals (builtins.elem host bundleHosts) cfg.bundleSkills.ids
    ++ cfg.foreignSkills.${host} or [ ];
  hostIds = lib.genAttrs (lib.attrNames hostDirs) idsInHost;
  knownIds = lib.unique (lib.concatLists (lib.attrValues hostIds));

  offFor = harness:
    lib.throwIfNot (harnessReads ? ${harness}) "skillsOff: unknown harness '${harness}'"
      (cfg.skillsOff.${harness} or [ ]);
  visibility = lib.mapAttrs
    (harness: reads: lib.genAttrs knownIds (id:
      if !(lib.any (host: builtins.elem id hostIds.${host}) reads) then "absent"
      else if builtins.elem id (offFor harness) then "off"
      else "on"))
    harnessReads;
  offLinks = lib.mapAttrs
    (harness: reads: lib.concatMap
      (host: map (id: "${hostDirs.${host}}/${id}")
        (lib.filter (id: builtins.elem id hostIds.${host}) (offFor harness)))
      reads)
    harnessReads;
  links =
    assert dietChecked;
    lib.listToAttrs (lib.concatLists (lib.mapAttrsToList
      (id: dirsByHost: lib.mapAttrsToList
        (host: dir: {
          name = "${dir}/${id}";
          value =
            if lib.hasSuffix "claude" host
            then resolvedSkills.${id}.claude
            else resolvedSkills.${id}.standard;
        })
        dirsByHost)
      placed));
in
{
  options.martin.agentSurface = {
    skills = lib.mkOption {
      type = lib.types.attrsOf (lib.types.submodule {
        options = {
          source = lib.mkOption { type = lib.types.either lib.types.path lib.types.package; };
          audience = lib.mkOption { type = lib.types.either lib.types.str (lib.types.listOf lib.types.str); };
        };
      });
      default = { };
      internal = true;
      description = "Skills linked by Home Manager. An audience is a name from skill-placement.nix or a list of host names.";
    };

    bundleSkills = {
      ids = lib.mkOption {
        type = lib.types.listOf lib.types.str;
        default = [ ];
        internal = true;
        description = "Bundle skill ids. The agent-skills input links them; Skill visibility only records where they land.";
      };
      audience = lib.mkOption {
        type = lib.types.either lib.types.str (lib.types.listOf lib.types.str);
        default = [ ];
        internal = true;
        description = "The audience the agent-skills input links the bundle into.";
      };
    };

    foreignSkills = lib.mkOption {
      type = lib.types.attrsOf (lib.types.listOf lib.types.str);
      default = { };
      internal = true;
      description = "Per skill host, skill ids another tool installs there, so a harness can still turn them off.";
    };

    skillsOff = lib.mkOption {
      type = lib.types.attrsOf (lib.types.listOf lib.types.str);
      default = { };
      internal = true;
      description = "Per harness, skill ids that the harness's own settings turn off.";
    };

    skillPlacement = lib.mkOption {
      type = lib.types.raw;
      readOnly = true;
      internal = true;
      description = "Resolved skill placement: host dirs, picker dirs, the home-relative links of every skill, and Skill visibility per harness.";
    };
  };

  config = {
    martin.agentSurface.skills = lib.mkIf pkgs.stdenv.hostPlatform.isDarwin placedSkills;

    martin.agentSurface.skillPlacement = {
      inherit hostDirs links harnessReads visibility offLinks;
      idsByHost = hostIds;
      offIds = lib.mapAttrs (_: states: lib.attrNames (lib.filterAttrs (_: state: state == "off") states)) visibility;
      pickerDirs = lib.getAttrs audiences.pickers hostDirs;
      targetsById = lib.mapAttrs (id: dirsByHost: map (dir: "${dir}/${id}") (lib.attrValues dirsByHost)) placed;
    };

    home.file = lib.mapAttrs (_: source: { inherit source; }) links // lib.optionalAttrs pkgs.stdenv.hostPlatform.isDarwin {
      ".config/agent-skills/personal-manifest.json".source = pkgs.writeText "personal-manifest.json"
        (builtins.toJSON (lib.getAttrs (lib.attrNames placedSkills) config.martin.agentSurface.skillPlacement.targetsById));
    };
  };
}
