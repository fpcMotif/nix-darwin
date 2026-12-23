{ config, lib, pkgs, ... }:

let
  skillTargetDirs = lib.escapeShellArgs (lib.attrValues config.martin.agentSurface.skillTargetDirs);
in
{
  home.activation.cleanupLegacyDotfiles = lib.hm.dag.entryBefore [ "checkLinkTargets" ] ''
    remove_path() {
      if [ -e "$1" ] || [ -L "$1" ]; then
        rm -rf -- "$1"
      fi
    }

    remove_legacy_path() {
      if [ -L "$1" ]; then
        case "$(${pkgs.coreutils}/bin/readlink -f "$1" || true)" in
          /nix/store/*) return 0 ;;
        esac
      fi
      remove_path "$1"
    }

    remove_legacy_path "$HOME/.zshrc"
    remove_legacy_path "$HOME/.zshenv"
    remove_legacy_path "$HOME/.zprofile"
    remove_legacy_path "$HOME/.gitconfig"

    remove_legacy_path "$HOME/.config/zsh/.zshrc"
    remove_legacy_path "$HOME/.config/zsh/.zshenv"
    remove_legacy_path "$HOME/.config/zsh/rc.d"
    remove_legacy_path "$HOME/.config/sheldon/plugins.toml"

    remove_legacy_path "$HOME/.config/starship.toml"
    remove_legacy_path "$HOME/.config/ghostty/config"
    remove_legacy_path "$HOME/.config/kitty/kitty.conf"
    remove_legacy_path "$HOME/.config/kitty/diff.conf"
    remove_legacy_path "$HOME/.config/git/config"
    remove_legacy_path "$HOME/.config/git/ignore"
    remove_legacy_path "$HOME/.config/jj/config.toml"

    remove_legacy_path "$HOME/.local/bin/claude"
    remove_legacy_path "$HOME/.local/bin/droid"

    # Remove hand-placed files that Nix now links, so activation can claim
    # them. settings.json stays: Claude mutates it at runtime.
    remove_legacy_path "$HOME/.claude/CLAUDE.md"

    # Drop the codedb-pro blocker hooks, and plain copies of hooks Nix now
    # links; a symlink there is already ours.
    for h in block-legacy-tools block-native-tools codedb-block-legacy codedbpro-gate \
             auto-verify-edit auto-log-error pre-compact-save post-compact-reload codedb-warmup; do
      f="$HOME/.claude/hooks/$h.sh"
      if [ -e "$f" ] && [ ! -L "$f" ]; then remove_legacy_path "$f"; fi
    done
    # codedbpro was registered only in ~/.mcp.json; nothing in the repo owns it.
    if [ -f "$HOME/.mcp.json" ] && ${pkgs.jq}/bin/jq -e ".mcpServers.codedbpro" "$HOME/.mcp.json" >/dev/null 2>&1; then
      tmp=$(mktemp)
      ${pkgs.jq}/bin/jq "del(.mcpServers.codedbpro)" "$HOME/.mcp.json" > "$tmp" && mv -- "$tmp" "$HOME/.mcp.json"
    fi
    for mcp_cfg in \
      "$HOME/.gemini/settings.json" \
      "$HOME/.gemini/antigravity/mcp_config.json" \
      "$HOME/.omp/agent/mcp.json" \
      "$HOME/.cursor/mcp.json" \
      "$HOME/.codeium/windsurf/mcp_config.json" \
      "$HOME/.config/devin/config.json" \
      "$HOME/.qwen/settings.json" \
      "$HOME/.trae/mcp.json" \
      "$HOME/.cline/data/settings/cline_mcp_settings.json" \
      "$HOME/.copilot/mcp-config.json" \
      "$HOME/.kiro/settings/mcp.json" \
      "$HOME/.mcp.json"; do
      if [ -f "$mcp_cfg" ] && [ ! -L "$mcp_cfg" ] && ${pkgs.jq}/bin/jq -e '.mcpServers.deepwiki != null' "$mcp_cfg" >/dev/null 2>&1; then
        tmp=$(mktemp)
        ${pkgs.jq}/bin/jq 'del(.mcpServers.deepwiki)' "$mcp_cfg" > "$tmp" && mv -- "$tmp" "$mcp_cfg"
      fi
    done
    if [ -f "$HOME/.codex/config.toml" ] && [ ! -L "$HOME/.codex/config.toml" ] && ${pkgs.gnugrep}/bin/grep -q '^\[mcp_servers\.deepwiki\]' "$HOME/.codex/config.toml" 2>/dev/null; then
      tmp=$(mktemp)
      ${pkgs.gawk}/bin/awk '
        /^\[mcp_servers\.deepwiki\]/ { skip = 1; next }
        skip && /^\[/ { skip = 0 }
        !skip { print }
      ' "$HOME/.codex/config.toml" > "$tmp" && mv -- "$tmp" "$HOME/.codex/config.toml"
    fi
    # aily-md is a per-project skill (Feishu aily docs); it leaves the global pickers.
    for d in ${skillTargetDirs}; do
      if [ -L "$HOME/$d/aily-md" ]; then remove_path "$HOME/$d/aily-md"; fi
    done
    # hyperframes and related video skills are per-project; prune them from global pickers.
    for d in ${skillTargetDirs} .gemini/skills; do
      for skill in hyperframes hyperframes-cli faceless-explainer hyperframes-animation hyperframes-registry hyperframes-creative general-video hyperframes-core hyperframes-audio hyperframes-studio media-use hyperframes-keyframes \
                   emil-animations emil-ask-emil emil-ask-lapse emil-borrow-a-brain emil-build-a-tool emil-color emil-component-design emil-design-foundations emil-design-system-docs emil-design-vocabulary emil-engineering-vocabulary emil-forms-and-inputs emil-get-creative emil-interaction-details emil-learn-taste emil-marketing-pages emil-mobile-native emil-package-my-work emil-performance emil-prep-for-prod emil-product-thinking emil-surfaces emil-touch-and-accessibility emil-typography emil-ui-polish emil-ui-review emil-unslop-code emil-unslop-design emil-unslop-writing emil-writing-skills \
                   agents-sdk basin cf-cli cloudflare cloudflare-email-service cloudflare-one cloudflare-one-migrations durable-objects gateway-workers k2 nextjs-on-cloudflare sandbox-migrate-to-next sandbox-next sandbox-stable turnstile-spin web-perf workers-best-practices workers-profiling wrangler \
                   chatgpt-to-pdf diagram-design drafts-media-intelligence-pipeline fidelity-experiment hallmark macos-harness rex skill-model-gap stageshow aube fnox mbx packslip pitchfork pixel-clone-landing-page nuclear-cqr; do
        if [ -L "$HOME/$d/$skill" ] || [ -d "$HOME/$d/$skill" ]; then remove_path "$HOME/$d/$skill"; fi
      done
      if [ -d "$HOME/$d" ]; then
        for link in "$HOME/$d"/*; do
          if [ -L "$link" ] && [ ! -e "$link" ]; then rm -f -- "$link"; fi
        done
      fi
    done
    remove_legacy_path "$HOME/.claude/claude.md"
    remove_legacy_path "$HOME/.claude/statusline-command.sh"
    # Code search hooks were hand-installed before Nix owned them. Clear the
    # flat copies so activation can place the store symlinks.
    remove_legacy_path "$HOME/.claude/hooks/search-guard.sh"
    remove_legacy_path "$HOME/.claude/hooks/read-guard.sh"
    remove_legacy_path "$HOME/.claude/hooks/search-warmup.sh"
    remove_legacy_path "$HOME/.local/bin/tg"
    remove_legacy_path "$HOME/.config/ripgrep/agent-config"
    # tgrep was retired 2026-09-14: a hand-installed binary plus a 43 GB index cache.
    remove_legacy_path "$HOME/.local/bin/tgrep"
    remove_legacy_path "$HOME/.cache/tgrep"

    remove_legacy_path "$HOME/.local/bin/opencode"
    remove_legacy_path "$HOME/.local/bin/opencode-electron"
    remove_legacy_path "$HOME/.local/bin/npm"
    remove_legacy_path "$HOME/.local/bin/npx"
    remove_legacy_path "$HOME/.local/bin/pnpm"

    remove_legacy_path "$HOME/.config/ghostty/themes/rose-pine-moon"
    remove_legacy_path "$HOME/.config/ghostty/unmanaged-backups"
    remove_legacy_path "$HOME/.config/zsh/.zcompdump"
    remove_legacy_path "$HOME/.config/crush/crush.json.bak"
    for f in "$HOME"/.config/zsh/.zcompdump.* "$HOME"/.config/crush/crush.json.bak.*; do
      [ -e "$f" ] && rm -f -- "$f"
    done
    for f in "$HOME"/result "$HOME"/result-*; do
      [ -L "$f" ] && rm -f -- "$f"
    done
    [ -L "$HOME/.gemini/config/skills" ] && rm -f -- "$HOME/.gemini/config/skills"

    # === Nix-owned agent-skill picker dirs ===
    # Home Manager won't replace a real dir with its symlink. Remove a live
    # non-symlink only where the new generation places a skill; leave the rest.
    purge_stale_skill_dirs() {
      local newGenFiles
      newGenFiles="$(readlink -e "$newGenPath/home-files" 2>/dev/null || true)"
      [ -n "$newGenFiles" ] || return 0

      local skills_rel
      for skills_rel in ${skillTargetDirs}; do
        local src="$newGenFiles/$skills_rel" dst="$HOME/$skills_rel"
        [ -d "$src" ] && [ -d "$dst" ] || continue

        local entry name live
        for entry in "$src"/*; do
          [ -e "$entry" ] || continue
          name="''${entry##*/}"
          live="$dst/$name"
          if [ -e "$live" ] && [ ! -L "$live" ]; then
            rm -rf -- "$live"
          fi
        done
      done
    }
    purge_stale_skill_dirs
  '';
}
