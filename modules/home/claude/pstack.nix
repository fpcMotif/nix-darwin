{ lib, pkgs, inputs, docLock ? true }:

let
  # Non-Claude agents get these as plain skills, not a plugin, so pstackTransform
  # rewrites plugin-only names. Skills with an installed equivalent are left out.
  pstackSkillsRoot = inputs.pstack-claude + "/plugins/pstack/skills";
  pstackPrinciples = builtins.filter (lib.hasPrefix "principle-")
    (builtins.attrNames (builtins.readDir pstackSkillsRoot));
  pstackSkills = [
    "poteto-mode"
    "how"
    "why"
    "architect"
    "arena"
    "swarm"
    "interrogate"
    "figure-it-out"
    "benchmark-checklist"
    "blast-radius"
    "correct"
    "reflect"
    "show-me-your-work"
    "create-verification-skill"
    "maintain-verification-skill"
  ] ++ lib.optional (builtins.pathExists (pstackSkillsRoot + "/no-prose/SKILL.md")) "no-prose";

  # Keep the trigger-line rewrites in pstackTransform in step with this.
  pstackAliases = [
    { name = "`verify`"; use = "the **browser-checks** skill, or the harness's browser and simulator tools"; }
    { name = "`/deslop`"; use = "the **simplify** skill (`/simplify`)"; }
    { name = "`/no-comments`"; use = "the Docs lock rule in CLAUDE.md: comments change only in docs work"; }
    { name = "`unslop`, `/unslop`"; use = "the Writing section of CLAUDE.md"; }
    { name = "`/technical-writing`"; use = "`~/.claude/guidance/documents.md` and the Writing section of CLAUDE.md; agent-facing docs follow the **writing-for-agents** skill"; }
    { name = "the bundled `babysit` skill"; use = "the Babysit playbook; no babysit skill is installed"; }
    { name = "`/tdd`"; use = "the mattpocock **tdd** skill: red-green slices, tests at seams"; }
    { name = "`plugin-dev:skill-development`, `skill-creator`"; use = "the **writing-for-agents** skill"; }
    { name = "`thermo-nuclear-code-quality-review`"; use = "the mattpocock **code-review** skill; the `thermos` plugin that ships the original is not installed"; }
    { name = "`~/.claude/pstack-models.md`"; use = "installed by nix; the role sheet every Models section defers to, and the one place to change a model"; }
    { name = "a leaf `principle-*` skill"; use = "the matching section of the **pstack-principles** skill"; }
  ];
  pstackPotetoAppendix = ''

    ## Names used in the playbooks

    The playbooks and references name skills from the original plugin. Each resolves here as follows.

  '' + lib.concatMapStringsSep "\n" (a: "- ${a.name} → ${a.use}") pstackAliases + ''


    ## Nix install

    Nix builds `scripts/node_modules` into the store with the install key that `bootstrap.ts` checks, so `watch-pr/watch-pr` and `watch-pr/ship-pr` run in place. Do not copy `scripts/` or run `bun install`.
  '';
  pstackTddTrigger = "- Test-first work, or a bug with a cheap local test target → the **tdd** skill (`/tdd`). It is the mattpocock skill installed here: one red-green slice at a time, tests at seams, and the failing run quoted before the fix. A bug that resists a first look builds its red loop with the **diagnosing-bugs** skill first.\n";
  pstackCommentRule =
    if docLock
    then "Comments change only in docs work, per the Docs lock in CLAUDE.md. There, keep a comment only for a non-obvious *why* the code can't show."
    else "Keep a comment only for a non-obvious *why* the code can't show.";
  pstackModelsIntro = "Role defaults. The Agent tool's `model` parameter takes only the aliases `fable`, `opus`, `sonnet`, and `haiku`, which the CLI version or an `ANTHROPIC_DEFAULT_<FAMILY>_MODEL` pin resolves. A full model id goes in an agent file's `model:` frontmatter, spawned without a `model` parameter. `~/.claude/pstack-models.md` is installed by nix with every role and overrides each line below; change a model there, not here.";
  pstackSlashOnlyIds = [
    "how"
    "why"
    "architect"
    "arena"
    "swarm"
    "interrogate"
    "figure-it-out"
    "correct"
    "reflect"
    "show-me-your-work"
    "create-verification-skill"
    "maintain-verification-skill"
  ];
  pstackDescriptions = {
    poteto-mode = "poteto style for concise prose, simple code, subagents, and verified work (/poteto-mode).";
    how = "Explain how a subsystem works, runtime flow, or package ownership before editing.";
    why = "Explain design rationale, regressions, postmortems, or data-backed thresholds.";
    architect = "Sketch types, signatures, and module structure before coding and guide implementation.";
    arena = "Run N parallel candidates on a task, pick a base, and graft strong parts from losers.";
    swarm = "Fan out N parallel workers, drain them, and synthesize one combined report.";
    interrogate = "Run adversarial multi-model review to break a change or design with proven runs.";
    figure-it-out = "Design an auditable hypothesis-loop playbook for large migrations or multi-part work.";
    benchmark-checklist = "Vet perf benchmarks for limits, noise, repeatability, and real work before reporting.";
    blast-radius = "Trace what a change could break beyond the diff and prove safety by running real code.";
    correct = "Turn recurring agent mistakes into architecture, types, lints, tests, then docs.";
    reflect = "Mine the active transcript for durable learnings and patch existing skills.";
    show-me-your-work = "Keep a TSV decision log (what, why, evidence, result) for long or unattended work.";
    create-verification-skill = "Generate a repo verification skill that drives the app like a real user.";
    maintain-verification-skill = "Audit a repo verification skill and feature map against source and live runs.";
    no-prose = "Replace enforceable agent prose with code, types, lints, tests, and blinded ablation.";
  };
  rewriteFrontmatterDesc = { skill, raw, description, maxLen, slashOnly ? false }:
    let
      parts = lib.splitString "\n---\n" raw;
      fm = builtins.head parts;
      rest = lib.concatStringsSep "\n---\n" (lib.drop 1 parts);
      fmLines = lib.splitString "\n" fm;
      folded = builtins.foldl'
        (acc: line:
          if lib.hasPrefix "description:" line then
            { found = true; skipping = true; lines = acc.lines ++ [ "description: ${builtins.toJSON description}" ]; }
          else if acc.skipping && (line == "" || lib.hasPrefix " " line || lib.hasPrefix "\t" line) then
            acc
          else
            { inherit (acc) found; skipping = false; lines = acc.lines ++ [ line ]; })
        { found = false; skipping = false; lines = [ ]; }
        fmLines;
      rewrittenFm = lib.concatStringsSep "\n" folded.lines;
      finalFm =
        if slashOnly && lib.hasPrefix "---\n" rewrittenFm
        then "---\ndisable-model-invocation: true\n" + lib.removePrefix "---\n" rewrittenFm
        else rewrittenFm;
    in
    assert lib.assertMsg (builtins.length parts >= 2 && lib.hasPrefix "---\n" raw) "${skill}: missing YAML frontmatter";
    assert lib.assertMsg folded.found "${skill}: missing description in frontmatter";
    assert lib.assertMsg (builtins.stringLength description <= maxLen) "${skill}: description exceeds ${toString maxLen} chars";
    assert lib.assertMsg (rewrittenFm != fm) "${skill}: description unchanged";
    { fm = finalFm; body = rest; };
  pstackGuardedRewrites = {
    poteto-mode = [
      "Copy its steps into the todolist tool first. A step you choose not to do stays in the list with a one-line `skip: <reason>`."
      "On Codex, read [`references/codex-tools.md`](references/codex-tools.md) for the Codex equivalent of a Claude tool, model, or skill named by these workflows. "
    ];
    show-me-your-work = [
      "Lead with the reviewer's model on its own line (`reviewed by <model>`), then list each flag pointing to specific rows or moments. \"No flags\" is a valid value. The model name is not."
    ];
    no-prose = [
      "Apply the **principle-encode-lessons-in-structure** skill"
    ];
    reflect = [
      "node \"<plugin>/skills/reflect/scripts/"
    ];
    arena = [ pstackArenaPanelRoles ];
    interrogate = [ pstackInterrogatePanelRole ];
  };
  # A panel's whole signal is diversity, and neither skill says what to do where
  # distinct families are unreachable (agy-tools.md:48, opencode-tools.md:63,
  # pi-tools.md:70). Without this it fans out four identical runners.
  pstackPanelDegradation = ''

    When the runtime cannot reach distinct model families, keep the panel on the parent model and say in the verdict that model diversity was not established. A panel that ran on one model is not an adversarial result.
  '';
  pstackArenaPanelRoles = ''
    - arena runners: `opus`, `fable`, `sonnet`, `haiku`
    - arena cross-judge pool: `opus`, `fable`, `sonnet`, `haiku`
  '';
  pstackInterrogatePanelRole = ''
    - interrogate reviewers: `opus`, `fable`, `sonnet`, `haiku`
  '';
  pstackGuardedAgentRewrites = {
    "poteto-agent.md" = [ "every Task spawn" ];
  };
  # Each pstack skill opens with a "read the platform mapping" line per runtime.
  # Only Claude Code runs here, so one pointer stays and the rest go. The cut is
  # local because cross-runtime routing is pstack's own feature upstream.
  pstackPlatformLine = runtime: ref:
    "On ${runtime}, read the [platform mapping](../poteto-mode/references/${ref}-tools.md), including its per-skill notes, before following this skill.\n\n";
  pstackPlatformLineWithFallback = runtime: ref:
    lib.removeSuffix "\n\n" (pstackPlatformLine runtime ref)
    + " If the relative link is missing, find `poteto-mode` in the skill catalog and open `references/${ref}-tools.md` from its directory.\n\n";
  pstackPlatformCuts = [
    {
      from = pstackPlatformLine "Codex" "codex";
      to = "On a runtime other than Claude Code, read that runtime's `../poteto-mode/references/<runtime>-tools.md` platform mapping, including its per-skill notes, before following this skill.\n\n";
    }
    { from = pstackPlatformLine "GitHub Copilot" "copilot"; to = ""; }
    { from = pstackPlatformLine "Muse" "muse"; to = ""; }
    { from = pstackPlatformLine "Antigravity" "agy"; to = ""; }
    { from = pstackPlatformLine "OpenCode 2" "opencode"; to = ""; }
    { from = pstackPlatformLine "Vibe" "vibe"; to = ""; }
    { from = pstackPlatformLineWithFallback "Freehand" "freehand"; to = ""; }
    { from = pstackPlatformLineWithFallback "DeepSeek Harness" "dsh"; to = ""; }
    # poteto-mode carries the same routing as one 13-runtime paragraph.
    {
      from = "On Codex, read [`references/codex-tools.md`](references/codex-tools.md) for the Codex equivalent of a Claude tool, model, or skill named by these workflows. ";
      to = "On another runtime, read that runtime's mapping under `references/` for its equivalent of a Claude tool, model, or skill named by these workflows. ";
    }
    { from = "No one of these mappings is a cross-runtime map."; to = "No one of those mappings is a cross-runtime map."; }
  ] ++ map
    (r: { from = "On ${r.runtime}, read [`references/${r.ref}.md`](references/${r.ref}.md) instead. "; to = ""; })
    [
      { runtime = "Pi"; ref = "pi-tools"; }
      { runtime = "GitHub Copilot"; ref = "copilot-tools"; }
      { runtime = "Muse"; ref = "muse-tools"; }
      { runtime = "MiniMax Code"; ref = "minimax-tools"; }
      { runtime = "Antigravity"; ref = "agy-tools"; }
      { runtime = "OMP"; ref = "omp-tools"; }
      { runtime = "Kimi Code CLI"; ref = "kimi-tools"; }
      { runtime = "Grok Build"; ref = "grok"; }
      { runtime = "DeepSeek Harness"; ref = "dsh-tools"; }
      { runtime = "OpenCode 2"; ref = "opencode-tools"; }
      { runtime = "Vibe"; ref = "vibe-tools"; }
      { runtime = "Freehand"; ref = "freehand-tools"; }
    ];
  missingRewriteTargets = targets: raw: builtins.filter (s: !(lib.hasInfix s raw)) targets;
  pstackTransform = id: { original, ... }:
    let
      drifted = missingRewriteTargets (pstackGuardedRewrites.${id} or [ ]) original;
      desc = pstackDescriptions.${id} or (throw "pstackDescriptions missing id '${id}'");
      split = rewriteFrontmatterDesc {
        skill = "pstack/${id}";
        raw = original;
        description = desc;
        maxLen = 95;
        slashOnly = builtins.elem id pstackSlashOnlyIds;
      };
      body = lib.replaceStrings
        (map (c: c.from) pstackPlatformCuts ++ [
          pstackArenaPanelRoles
          pstackInterrogatePanelRole
          "with the **in-your-own-words** skill,"
          "pstack:poteto-agent"
          "pstack:effort-"
          "Plugin agents register under the plugin namespace. The bare name `poteto-agent` errors."
          "Plugin agents register under the plugin namespace; the bare name `poteto-agent` errors."
          "- Prose, your reply included → **unslop**. Docs, PR descriptions, commit messages → **technical-writing**, on top of **unslop**."
          "Write it through `unslop`"
          "Run the finder at `skills/reflect/scripts/find-transcript.mjs` under the installed plugin"
          "node <plugin>/skills/reflect/scripts/"
          "node \"<plugin>/skills/reflect/scripts/"
          "node <plugin>/skills/poteto-mode/scripts/check-playbooks.mjs"
          "For a pstack skill, also say that the copy becomes a separate skill named `<skill>`, beside the plugin's own copy (`pstack:<skill>` on Claude Code). pstack's routing can keep invoking the plugin's copy, so the edit is certain to apply only when the copy is invoked by its own name."
          "plugin-dev:skill-development"
          "- Before commit → `/deslop`. Before review → **no-comments**.\n"
          "(the **unslop** skill applies to log text too)"
          "- Shipping UI / IDE / CLI → the driver skill. `run` ships with Claude Code and the model can invoke it for CLIs, TUIs, servers, and browser or Electron apps. The bundled `verify` runs only when the user types `/verify`, so for UIs use the project `verify` skill at `.claude/skills/verify/` (generate it with `/create-verification-skill`) and fall back to `run` when the repo has none."
          "- A fork you could settle by running something → prototype it per `playbooks/prototype.md` instead of asking."
          "Read the leaf skill in full for any principle you apply. Each entry names when it applies. Each leaf is the **principle-<title>** skill, with the title in kebab case, hyphens kept and other punctuation dropped, unless the entry gives its name."
          "Cite only principles whose leaf SKILL.md you read this session."
          " principle skill"
          "Use the session's task-tracking tools for the todolist. On Claude Code these are `TaskCreate` and `TaskUpdate`, or `TodoWrite` when configured. Availability depends on the model; `CLAUDE_CODE_ENABLE_TODO_TOOLS=1` enables them through the environment or a project's `.claude/settings.local.json` `env` block. See the [task-tool documentation](https://code.claude.com/docs/en/tools-reference#task-tool-availability). If no task-tracking tool is available, keep an uncommitted `todo.md` Markdown checklist in the work dir, next to the decision trail, with the playbook steps verbatim and each `skip: <reason>` line. When several sessions share the checkout, name it `.audit/<task-slug>.todo.md`, beside that session's `.audit/<task-slug>.tsv` trail, so they never write one file. In the Claude desktop app, `mcp__ccd_turn__update_plan` asks for items of about seven words. Give it that short plan, and keep this checklist as well, with the playbook steps verbatim and each `skip: <reason>` line."
          "Spawn one `Agent` subagent with `subagent_type: \"general-purpose\"` and `readonly: true` that explores and explains in one pass. Give it the user's question and this brief:"
          "For changed: one PR of proven corrections, re-read every changed file first."
          "Before handing back, spawn a subagent on a model from another family than the one that did the work. Self-review is not a substitute."
          "Keep every item the playbook's reply names, each rendered as prose, with no section headers."
          "Role defaults, stamped from `plugins/pstack/models.json` (edit there, rerun `tools/generate.mjs`). A matching role line in the `pstack-models.md` override sheet overrides each at runtime; `/setup-pstack` writes it and lists its path per runtime."
          "Copy its steps into the todolist tool first. A step you choose not to do stays in the list with a one-line `skip: <reason>`."
          "Lead with the reviewer's model on its own line (`reviewed by <model>`), then list each flag pointing to specific rows or moments. \"No flags\" is a valid value. The model name is not."
          "Apply the **principle-encode-lessons-in-structure** skill"
          "`/setup-pstack` writes `pstack-models.md`, whose per-role lines"
          "`/setup-pstack` writes it and lists its path per runtime"
          "(`/setup-pstack` lists its path per runtime)"
          "`/setup-pstack`"
          "claude-opus-5-6"
          "claude-opus-5-5"
          "claude-opus-5"
          "claude-opus-4-8"
          "claude-opus-4-6"
          "claude-fable-5-2"
          "claude-fable-5-1"
          "claude-fable-5"
          "claude-sonnet-5-6"
          "claude-sonnet-5-5"
          "claude-sonnet-5"
          "claude-sonnet-4-6"
          "claude-haiku-5-5"
          "claude-haiku-4-5"
          " — "
          "—"
        ])
        (map (c: c.to) pstackPlatformCuts ++ [
          (pstackArenaPanelRoles + pstackPanelDegradation)
          (pstackInterrogatePanelRole + pstackPanelDegradation)
          "in your own words,"
          "poteto-agent"
          "effort-"
          "The agent lives in `~/.claude/agents`, so the bare name resolves."
          "The agent lives in `~/.claude/agents`, so the bare name resolves."
          "- Prose, your reply included → the Writing section of CLAUDE.md, and **Writing the reply** below. Docs, PR descriptions, commit messages → `~/.claude/guidance/documents.md` on top of that. Agent-facing prose → the **writing-for-agents** skill."
          "Write it through the Writing section of CLAUDE.md"
          "Run `find-transcript.mjs` inside `reflect/scripts/`"
          "bun ~/.claude/skills/reflect/scripts/"
          "bun \"$HOME/.claude/skills/reflect/scripts/"
          "check-playbooks"
          "These skills are Nix-managed symlinks under `~/.claude/skills/` and `~/.agents/skills/`, so route edits back to the source repository."
          "writing-for-agents"
          (pstackTddTrigger + "- Before commit → the **simplify** skill (`/simplify`). Before review → check comments. " + pstackCommentRule + "\n")
          "(the Writing section of CLAUDE.md applies to log text too)"
          "- Shipping UI / IDE / CLI → the driver skill: `run` (a Claude Code built-in) for CLIs and TUIs. For UIs, the **browser-checks** skill or the harness's browser and simulator tools, which the playbooks call `verify`."
          "- A fork you could settle by running something → sketch it with the **prototype** skill (`/prototype`) instead of asking. It keeps the sketch as a primary source on a `prototype/<name>` branch."
          "Every **principle-…** id below is a section of the **pstack-principles** skill. Read that section in full for any principle you apply. Each entry names when it applies."
          "Cite only principles whose section you read this session."
          " section in pstack-principles"
          "Use the session's task-tracking tools (`TaskCreate` and `TaskUpdate` on Claude Code) for multi-step playbooks. Skip verbatim checklist copies on single-context tasks."
          "Answer narrow lookups directly with `bgrep` or the `mcp__fff__*` tools. For broad subsystem walkthroughs, spawn one `Agent` subagent with `subagent_type: \"general-purpose\"` (instructing it not to edit files) that explores and explains in one pass. Give it the user's question and this brief:"
          "For changed: one PR of proven corrections, verified with `jj diff`."
          "For high-stakes, contested, or multi-hour unattended runs, spawn an independent reviewer (a different model family when available) before handing back. Skip for short or low-risk runs where direct verification proves the outcome."
          "Keep every item the playbook's reply names, in the shape the Final report section of CLAUDE.md sets."
          pstackModelsIntro
          "Track its steps in the todolist when the work spans several contexts or runs unattended; a step you choose not to do then stays in the list with a one-line `skip: <reason>`."
          "When a reviewer ran, lead with its model on its own line (`reviewed by <model>`); otherwise write `no cross-model review` and the reason. Then list each flag pointing to specific rows or moments. \"No flags\" is a valid value."
          "Apply the **principle-encode-lessons-in-structure** section of the **pstack-principles** skill"
          "Nix writes `~/.claude/pstack-models.md`, whose per-role lines"
          "nix installs it at `~/.claude/pstack-models.md`"
          "(nix installs it at `~/.claude/pstack-models.md`)"
          "`~/.claude/pstack-models.md`"
          "opus"
          "opus"
          "opus"
          "opus"
          "opus"
          "fable"
          "fable"
          "fable"
          "sonnet"
          "sonnet"
          "sonnet"
          "sonnet"
          "haiku"
          "haiku"
          ", "
          ", "
        ])
        split.body;
      platformLeft = builtins.filter (c: lib.hasInfix c.from body) pstackPlatformCuts;
      nodeLeft = builtins.filter builtins.isList (builtins.split "(node [^ `\"]*\\.m?js)" body);
      # A skill that still routes per runtime must carry the Codex line the
      # pointer replaces, or the whole preamble would be cut with nothing left
      # in its place.
      platformAnchored = !(lib.hasInfix "platform mapping](../poteto-mode/references/" original)
        || lib.hasInfix (pstackPlatformLine "Codex" "codex") original;
    in
    assert lib.assertMsg (drifted == [ ]) "pstack/${id}: rewrite target drifted upstream: ${builtins.toJSON drifted}";
    assert lib.assertMsg platformAnchored "pstack/${id}: platform preamble lost its Codex anchor line";
    assert lib.assertMsg (platformLeft == [ ]) "pstack/${id}: platform boilerplate survived the cut";
    assert lib.assertMsg (nodeLeft == [ ]) "pstack/${id}: upstream added a node script call; rewrite it to bun: ${builtins.toJSON nodeLeft}";
    split.fm + "\n---\n" + body + lib.optionalString (id == "poteto-mode") pstackPotetoAppendix;

  # The 23 principle leaves as one module, one section per upstream id, so
  # poteto-mode's index still names each id. Upstream edits flow through.
  extractDesc = raw:
    let
      fm = builtins.head (lib.splitString "\n---\n" raw);
      descLines = builtins.filter (lib.hasPrefix "description:") (lib.splitString "\n" fm);
      trimmed =
        if descLines == [ ] then ""
        else lib.strings.trim (lib.removePrefix "description:" (builtins.head descLines));
    in
    if lib.hasPrefix "\"" trimmed && lib.hasSuffix "\"" trimmed
    then builtins.substring 1 (builtins.stringLength trimmed - 2) trimmed
    else if lib.hasPrefix "'" trimmed && lib.hasSuffix "'" trimmed
    then builtins.substring 1 (builtins.stringLength trimmed - 2) trimmed
    else trimmed;
  pstackPrincipleSections = lib.concatMapStringsSep "\n"
    (id:
      let
        raw = builtins.readFile (pstackSkillsRoot + "/${id}/SKILL.md");
        desc = extractDesc raw;
        leafBody = lib.concatStringsSep "\n---\n" (lib.drop 1 (lib.splitString "\n---\n" raw));
        linked = lib.replaceStrings [ "(../principle-" "/SKILL.md)" "the **typescript-best-practices** skill" ] [ "(#principle-" ")" "`~/.claude/guidance/languages/typescript.md`" ] leafBody;
      in
      "## ${id}\n" + lib.optionalString (desc != "") "\n${desc}\n" + linked)
    pstackPrinciples;
  pstackPrinciplesDesc = "pstack's ${toString (builtins.length pstackPrinciples)} principles by id. Read when poteto-mode's Principles index names one.";
  pstackPrinciplesSkill =
    assert lib.assertMsg (builtins.stringLength pstackPrinciplesDesc <= 95) "pstack-principles description exceeds 95 chars";
    ''
      ---
      name: pstack-principles
      description: ${pstackPrinciplesDesc}
      ---

      # pstack principles

      One section per principle, headed by its upstream id. poteto-mode's Principles index says when each applies.

    '' + pstackPrincipleSections;

  # ~/.claude/pstack-models.md: a role line here overrides each skill's
  # default model, so this sheet is the one place model routing lives.
  pstackModelRoles = [
    { role = "feature, refactoring"; models = "sonnet"; tier = "worker"; }
    { role = "bug-fix"; models = "opus"; tier = "primary"; }
    { role = "perf-issue"; models = "opus"; tier = "primary"; }
    { role = "hillclimb"; models = "sonnet"; tier = "worker"; }
    { role = "judgment and prose"; models = "opus"; tier = "primary"; }
    { role = "strongest judgment"; models = "fable"; tier = "strongest"; }
    { role = "arena runners"; models = "opus, fable, sonnet, haiku"; tier = "panel"; }
    { role = "arena cross-judge pool"; models = "opus, fable, sonnet, haiku"; tier = "panel"; }
    { role = "swarm workers"; models = "sonnet"; tier = "worker"; }
    { role = "interrogate reviewers"; models = "opus, sonnet, haiku"; tier = "panel"; }
  ];
  pstackTiers = [ "worker" "primary" "strongest" "panel" ];
  pstackModelsSheetText = ''
    # pstack model configuration

    Nix-owned: modules/home/claude/pstack.nix, pstackModelRoles. One line per pstack role; each overrides the default the skill's Models section states. Values are the Agent tool's aliases, which the CLI version or an `ANTHROPIC_DEFAULT_<FAMILY>_MODEL` pin resolves.

  '' + pstackRoleLines + pstackTierTable;
  pstackModelsSheet = pkgs.writeText "pstack-models.md" pstackModelsSheetText;
  pstackRoleLines = lib.concatMapStringsSep "\n" (r: "${r.role}: ${r.models}") pstackModelRoles + "\n";

  # Which harness root binds which role, and why five cannot: pstack-roots.md
  # beside this file. Pi is the one other root that takes the Claude aliases,
  # resolving each for the session's provider (pi-tools.md:58-65).
  pstackModelsSheetPi = pkgs.writeText "pstack-models.md" (''
    # pstack model configuration

    Nix-owned: modules/home/claude/pstack.nix, pstackModelRoles. One line per pstack role, overriding the default the skill's Models section states. Pi passes the alias as the `agent` tool's `model` and resolves it for the session's provider. Where the provider has no column in the Pi mapping's alias table and Pi holds no `anthropic` credentials, every alias resolves to an `anthropic/*` id and the call fails, so add a `pi models: opus=<provider/id>, sonnet=<provider/id>` line here before relying on these.

  '' + pstackRoleLines + pstackTierTable);

  # For a root whose own ids the aliases are not. A sheet of them there reads as
  # configuration and binds nothing, since the runtime drops what it cannot
  # resolve, so this one carries the tier alone.
  pstackModelsSheetTiers = pkgs.writeText "pstack-models.md" (''
    # pstack model configuration

    Nix-owned: modules/home/claude/pstack.nix, pstackModelRoles. The Claude Code aliases this sheet holds on Claude Code are deliberately absent: they are not this runtime's model ids, and a role line naming one is dropped rather than honoured. Take the tier from the table below, then pick a configured model of that tier from the list the runtime itself reports. Treat a tier as intent, not as a model choice the user made: name a specific model only when the user asks for one.
  '' + pstackTierTable);

  # Aliases are Claude Code's and resolve nowhere else, so the tier is what
  # crosses a harness boundary. The four words are the categories the runtime
  # references already use (codex-tools.md:62-65).
  pstackTierTable =
    assert lib.assertMsg (lib.all (r: builtins.elem r.tier pstackTiers) pstackModelRoles)
      "pstackModelRoles: a role carries a tier outside ${builtins.toJSON pstackTiers}";
    ''

    ## Tier per role

    Read the tier rather than a Claude Code alias on any runtime where those aliases do not resolve. The runtime's `poteto-mode/references/<runtime>-tools.md` maps each word to its own models: `worker` is its fast code model, `strongest` its strongest, `primary` its main model, and `panel` means run the role across distinct model families. A runtime that cannot reach distinct families keeps the panel on the parent model and says in the verdict that model diversity was not established.

    | Role | Tier |
    | --- | --- |
  '' + lib.concatMapStringsSep "\n" (r: "| ${r.role} | ${r.tier} |") pstackModelRoles + "\n";

  # bootstrap.ts runs `bun install` in scripts/ unless node_modules matches bun.lock.
  # The store is read-only, so node_modules ships prebuilt. A bun.lock change
  # upstream breaks outputHash; take the new hash from the build error.
  pstackPotetoScriptsSrc = pstackSkillsRoot + "/poteto-mode/scripts";
  pstackPotetoNodeModules = pkgs.stdenvNoCC.mkDerivation {
    name = "pstack-poteto-mode-node-modules";
    src = pstackPotetoScriptsSrc;
    nativeBuildInputs = [ pkgs.bun ];
    dontConfigure = true;
    dontFixup = true;
    buildPhase = ''
      export HOME=$TMPDIR
      bun install --frozen-lockfile --production --ignore-scripts --no-progress
    '';
    installPhase = ''
      mv node_modules "$out"
    '';
    outputHashMode = "recursive";
    outputHashAlgo = "sha256";
    outputHash = "sha256-2aTzrxVZvURXL+MimBZzH36C6IUmKvxlztu+2NLiLZg=";
  };
  pstackPotetoScripts = pkgs.runCommand "pstack-poteto-mode-scripts" { preferLocalBuild = true; } ''
    cp -r ${pstackPotetoScriptsSrc} "$out"
    chmod -R u+w "$out"
    cp -r ${pstackPotetoNodeModules} "$out/node_modules"
    chmod -R u+w "$out/node_modules"
    { cat "$out/package.json"; printf '\0'; cat "$out/bun.lock"; } | sha256sum | cut -d' ' -f1 \
      > "$out/node_modules/.poteto-mode-tools-install-key"
  '';

  pstackWorkerText =
    let
      raw = builtins.readFile (pstackSkillsRoot + "/poteto-mode/worker.md");
      rewritten = lib.replaceStrings
        [ "- PR body: 40 lines at most, with these `##` headings in this order, empty ones dropped: `Why`, `What changed`, `Scope`, `Tradeoffs`, `Blast Radius`, `Verification`." ]
        [ "- PR body: use the `pr` skill template (`## Summary`, `## Evidence`, `## Merge Danger`) and pass `-F FILE`." ]
        raw;
    in
    assert lib.assertMsg (rewritten != raw) "pstack worker.md PR body line drifted upstream";
    rewritten;

  pstackAgyToolsText =
    let
      raw = builtins.readFile (pstackSkillsRoot + "/poteto-mode/references/agy-tools.md");
      from = [
        "Run `rg` to search file contents and `rg --files` or `fd` to find files via `run_command`"
        "`search_web` or `curl` via `run_command`"
        "or a manual `git worktree add` path named in `Prompt`"
        "use `Workspace: \"share\"` or `git worktree add` for writing workers"
        "pass it anything that `gh` or `curl` has to fetch"
      ];
      to = [
        "Run `bgrep -n PAT DIR` (or `mcp_fff_grep`) to search file contents and `fd` (or `mcp_fff_find_files`) to find files via `run_command`"
        "`search_web` or `ax URL` via `run_command`"
        "or `agent-checkout create-many` paths named in `Prompt` (JJ workspaces in `.jj` repos)"
        "use `agent-checkout create-many` for writing workers in `.jj` repos, where `Workspace: \"share\"` fails, and `Workspace: \"share\"` in Git-only repos"
        "pass it anything that `gh` or `ax` has to fetch"
      ];
      rewritten = lib.replaceStrings from to raw;
    in
    assert lib.assertMsg (lib.all (s: lib.hasInfix s raw) from) "pstack agy-tools.md drifted upstream";
    assert lib.assertMsg (rewritten != raw) "pstack agy-tools.md rewrite had no effect";
    rewritten;

  pstackSkillDrv = id: pkgs.runCommand "pstack-skill-${id}"
    {
      preferLocalBuild = true;
      passthru.hasDisableModelInvocation = builtins.elem id pstackSlashOnlyIds;
    } ''
    mkdir -p "$out"
    shopt -s nullglob
    for f in ${pstackSkillsRoot}/${id}/*; do
      fname="$(basename "$f")"
      if [ "${id}/$fname" = "poteto-mode/scripts" ]; then
        cp -r ${pstackPotetoScripts} "$out/scripts"
      elif [ "${id}/$fname" = "poteto-mode/worker.md" ]; then
        cp ${pkgs.writeText "worker.md" pstackWorkerText} "$out/worker.md"
        chmod 0444 "$out/worker.md"
      elif [ "${id}/$fname" = "poteto-mode/references" ]; then
        mkdir -p "$out/references"
        for rf in "$f"/*; do
          rname="$(basename "$rf")"
          if [ "$rname" = "agy-tools.md" ]; then
            cp ${pkgs.writeText "agy-tools.md" pstackAgyToolsText} "$out/references/agy-tools.md"
            chmod 0444 "$out/references/agy-tools.md"
          else
            ln -s "$rf" "$out/references/$rname"
          fi
        done
      elif [ "$fname" != "SKILL.md" ]; then
        ln -s "$f" "$out/$fname"
      fi
    done
    cp ${pkgs.writeText "SKILL.md" (pstackTransform id { original = builtins.readFile (pstackSkillsRoot + "/${id}/SKILL.md"); dependencies = ""; })} "$out/SKILL.md"
    chmod 0444 "$out/SKILL.md"
  '';

  pstackPrinciplesDrv = pkgs.runCommand "pstack-skill-pstack-principles" { preferLocalBuild = true; } ''
    mkdir -p "$out"
    cp ${pkgs.writeText "SKILL.md" pstackPrinciplesSkill} "$out/SKILL.md"
    chmod 0444 "$out/SKILL.md"
  '';

  pstackDrvs = lib.listToAttrs (map (id: { name = id; value = pstackSkillDrv id; }) pstackSkills) // {
    pstack-principles = pstackPrinciplesDrv;
  };

  pstackCheckPlaybooks = pkgs.writeShellApplication {
    name = "check-playbooks";
    runtimeInputs = [ pkgs.bun pkgs.bat pkgs.coreutils ];
    text = ''
      show=
      if [ "''${1:-}" = --show ]; then show=1; shift; fi
      status=0
      bun ${pstackDrvs.poteto-mode}/scripts/check-playbooks.mjs "$@" || status=$?
      if [ -n "$show" ]; then
        shopt -s nullglob
        files=("$HOME"/.agents/playbooks/*.md)
        root=$(realpath "''${1:-.}")
        if [ "$root" != "$(realpath "$HOME")" ]; then files+=("$root"/.agents/playbooks/*.md); fi
        if [ ''${#files[@]} -gt 0 ]; then bat -pp "''${files[@]}"; fi
      fi
      exit "$status"
    '';
  };

  # The agent description is a context pointer the lead reads on every turn,
  # so it states what the agent is and when to pick it, and leaves the
  # "read SKILL.md first" instruction to the body, which already carries it.
  pstackAgentText = name:
    let
      raw = builtins.readFile (inputs.pstack-claude + "/plugins/pstack/agents/${name}");
      drifted = missingRewriteTargets (pstackGuardedAgentRewrites.${name} or [ ]) raw;
    in
    assert lib.assertMsg (drifted == [ ]) "pstack agent ${name}: rewrite target drifted upstream: ${builtins.toJSON drifted}";
    lib.replaceStrings
      [
        "description: Delegate subagent for code-writing and helper tasks spawned during a `/poteto-mode` run. Use for delegates, not as the runner for `/poteto-mode` itself. Spawn a fresh `poteto-agent` for each new task, and resume one only in the strict cases that poteto-mode's Subagents section names. Reads the `poteto-mode` skill's `SKILL.md` in full before any work, including its inline Principles index. Substituting `general-purpose` skips that read and drifts."
        "Read the `poteto-mode` skill's `SKILL.md` in full before doing any work, including its inline Principles index. Use the absolute path your parent gave you. With no path, before any other work, search `\${CLAUDE_CODE_PLUGIN_CACHE_DIR:-\${CLAUDE_CONFIG_DIR:-$HOME/.claude}/plugins}/` for a file whose path ends in `skills/poteto-mode/SKILL.md`. If more than one file matches, use the copy whose `.claude-plugin/plugin.json` has the highest `version`. Your skill catalog hides this skill, so a missing catalog entry does not mean pstack is absent. If no such file exists, stop and tell your parent."
        "Navigate to a leaf `principle-*` skill whenever you apply that principle."
        "every Task spawn"
      ]
      [
        # Without a model line the agent inherits the parent, so every playbook
        # step runs at the lead's model. sonnet matches the feature,
        # refactoring role these delegates actually do.
        "description: Subagent for poteto-mode playbook steps. Follows pre-packed briefs directly and reads poteto-mode or principles only when named. Spawn a fresh poteto-agent per task; resume an existing one only when you need its checkout, uncommitted changes, or live process.\nmodel: sonnet"
        "When the caller brief already supplies exact file paths, constraints, and verify commands, skip reading `poteto-mode/SKILL.md` in full and start directly on the task. Batch independent Read, Edit, and Bash calls in the same turn instead of serializing one tool call per turn. Open `~/.claude/skills/poteto-mode/SKILL.md` (or `~/.agents/skills/poteto-mode/SKILL.md`, or the path your parent gave you) only when the brief names a playbook or leaves workflow rules unspecified."
        "Open the matching section of the `pstack-principles` skill (`~/.claude/skills/pstack-principles/SKILL.md`) only when the brief names a principle."
        "every Agent spawn"
      ]
      raw;
in
{
  inherit pstackSkillsRoot pstackPrinciples pstackSkills pstackSlashOnlyIds pstackDescriptions
    pstackAliases pstackTransform pstackPrinciplesSkill pstackModelRoles pstackModelsSheetText
    pstackModelsSheet pstackModelsSheetPi pstackModelsSheetTiers
    pstackDrvs pstackCheckPlaybooks pstackAgentText pstackPotetoAppendix pstackPotetoScripts pstackAgyToolsText;
}
