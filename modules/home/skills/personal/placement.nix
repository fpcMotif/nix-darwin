{
  everywhere = [
    "annotated-screenshot"
    "design-an-interface"
    "installer"
    "lint-baseline"
    "notebooklm"
    "prompt-coach"
    "qa"
    "request-refactor-plan"
    "review-diagrams"
    "show-me"
    "term-radar"
    "verified-architecture-review"
  ];

  pack-design = [
    "apple-design"
    "break-ui"
    "emil-design-eng"
    "emil-prototype"
    "emil-unslop-code"
    "emil-unslop-writing"
    "make-interfaces-feel-better"
  ];

  pack-motion = [
    "animate"
    "find-animation-opportunities"
    "improve-animations"
    "review-animations"
  ];

  pack-mobile = [
    "animate-expo"
    "mobile-native"
  ];

  pack-convex = [
    "design"
  ];

  outside-claude = [
    "aily-runon-splitting"
    "animation-vocabulary"
    "ast-grep-boundary-checker"
    "autoresearch"
    "bun-native-boundary-checker"
    "carbone-studio-template-audit"
    "chronicle"
    "clashmi-to-surge-profile"
    "claude-handoff"
    "claude-md-improver"
    "compiled-regex-flags-gotcha"
    "drafts-automation-golden-rule"
    "drafts-batch-classification-and-tagging"
    "drafts-cloudkit-sync-diagnosis"
    "drafts-jxa-batch-ops"
    "drafts-ledger-audit-pipeline"
    "drafts-youtube-key-abstracts"
    "edit-article"
    "eli5"
    "feishu-docx-markdown-importer"
    "feishu-sop-mermaid-table-extraction"
    "floodlight-ci-diagnosis"
    "gemini-vision-fidelity-reviewer"
    "ground-truth-audit"
    "land-autoresearch-work-to-main"
    "lark-cli-setup"
    "loop-me"
    "macos-app-bundle-size-optimization"
    "macos-app-visual-qa"
    "macos-drafts-query-and-sync"
    "macos-drag-drop-permission-onboarding"
    "macos-rust-dyld-linkedit-fix"
    "macos-swift-xcode-build"
    "nix-agent-skills"
    "nix-config-land-autoupdate-main"
    "nix-config-zsh-key-plane"
    "obsidian-vault"
    "oklch-color-conversion"
    "omp-completion-and-advisor"
    "pi-keybinding-conflict-resolution"
    "pick-ui-library"
    "plasmo-mermaid-bundling"
    "portless-dev-server"
    "prime-agent-rlm"
    "procedural-ascii-canvas-shaders"
    "qmd"
    "qmd-nix-darwin-setup"
    "react-vite-singlefile-html"
    "remctl-macos-reminders"
    "shadcn-cn-migration"
    "skill-creator"
    "spec-gap-analysis"
    "specfit-pdf-extractor"
    "ste80"
    "stylex-wxt-vite-integration"
    "surge-proxy-benchmark"
    "ubiquitous-language"
    "unicorn-studio-scene-cloning"
    "varlock-setup"
    "writing-beats"
    "writing-fragments"
    "writing-shape"
    "yt-takeout-pipeline"
  ];

  codex-family = [
    "antithesis-agent-browser"
    "antithesis-debug"
    "antithesis-documentation"
    "antithesis-launch"
    "antithesis-query-logs"
    "antithesis-research"
    "antithesis-setup"
    "antithesis-setup-k8s"
    "antithesis-skills-feedback"
    "antithesis-triage"
    "antithesis-workload"
  ];

  hosts = {
    ask-sonner = [ "agents" "codex" "gemini" "skillshub" "omp" ];
    clean = [ "agents" "claude" "codex" "gemini" ];
    drafts-ledger = [ "agents" "codex" "gemini" "omp-skills" "skillshub" ];
    manage-taskboard = [ "agents" "gemini" ];
    seeded-landing-direction = [ "agents" "codex" "gemini" "skillshub" ];
    seedmux-team = [ "agents" "claude" "gemini" ];
    simplify = [ "agents" "codex" "gemini" "omp-skills" ];
    surge = [ "agents" "claude" "codex" "gemini" ];
    tailwind-to-stylex = [ "agents" "gemini" "omp-skills" ];
    write-swift = [ "agents" "codex" "gemini" "skillshub" "omp" ];
  };
}
