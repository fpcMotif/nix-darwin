{
  everywhere = [
    "annotated-screenshot"
    "eli5"
    "fast-orchestration"
    "installer"
    "lint-baseline"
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

  pack-antithesis = [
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

  pack-feishu = [
    "aily-runon-splitting"
    "carbone-studio-template-audit"
    "feishu-docx-markdown-importer"
    "feishu-sop-mermaid-table-extraction"
    "gemini-vision-fidelity-reviewer"
    "ground-truth-audit"
    "lark-cli-setup"
    "specfit-pdf-extractor"
  ];

  pack-drafts = [
    "drafts-automation-golden-rule"
    "drafts-batch-classification-and-tagging"
    "drafts-cloudkit-sync-diagnosis"
    "drafts-jxa-batch-ops"
    "drafts-ledger-audit-pipeline"
    "drafts-youtube-key-abstracts"
    "macos-drafts-query-and-sync"
  ];

  pack-writing = [
    "edit-article"
    "ste80"
    "writing-beats"
    "writing-fragments"
    "writing-shape"
  ];

  pack-web = [
    "animation-vocabulary"
    "ask-sonner"
    "oklch-color-conversion"
    "pick-ui-library"
    "plasmo-mermaid-bundling"
    "procedural-ascii-canvas-shaders"
    "react-vite-singlefile-html"
    "shadcn-cn-migration"
    "stylex-wxt-vite-integration"
    "tailwind-to-stylex"
    "unicorn-studio-scene-cloning"
  ];

  pack-macos = [
    "clashmi-to-surge-profile"
    "compiled-regex-flags-gotcha"
    "floodlight-ci-diagnosis"
    "land-autoresearch-work-to-main"
    "macos-app-bundle-size-optimization"
    "macos-app-visual-qa"
    "macos-drag-drop-permission-onboarding"
    "macos-rust-dyld-linkedit-fix"
    "macos-swift-xcode-build"
    "nix-config-zsh-key-plane"
    "pi-keybinding-conflict-resolution"
    "portless-dev-server"
    "qmd-nix-darwin-setup"
    "remctl-macos-reminders"
    "surge-proxy-benchmark"
    "yt-takeout-pipeline"
  ];

  outside-claude = [
    "ast-grep-boundary-checker"
    "bun-native-boundary-checker"
    "loop-me"
    "obsidian-vault"
    "qmd"
    "skill-creator"
    "spec-gap-analysis"
    "varlock-setup"
  ];

  hosts = {
    chronicle = [ "codex" ];
    clean = [ "agents" "claude" "codex" "gemini" ];
    drafts-ledger = [ "agents" "codex" "gemini" "omp-skills" "skillshub" ];
    manage-taskboard = [ "agents" "gemini" ];
    omp-completion-and-advisor = [ "omp" ];
    seeded-landing-direction = [ "agents" "codex" "gemini" "skillshub" ];
    simplify = [ "agents" "codex" "gemini" "omp-skills" ];
    surge = [ "agents" "claude" "codex" "gemini" ];
    write-swift = [ "agents" "codex" "gemini" "skillshub" "omp" ];
  };
}
