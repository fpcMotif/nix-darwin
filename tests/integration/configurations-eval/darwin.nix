ctx:

let
  inherit (ctx) helpers lib evalsOk darwinSystem darwinConfig darwinHome user hasPackage;
in
[
  (helpers.assertTest "darwin-f-evaluates"
    (evalsOk darwinSystem)
    "darwinConfigurations.f.system should evaluate")

  (helpers.assertTest "darwin-primary-user"
    (darwinConfig.system.primaryUser == user)
    "Darwin primary user should match ${user}")

  (helpers.assertTest "darwin-codex-layered-config"
    (
      let
        codexDefaults = darwinConfig.environment.etc."codex/config.toml".text;
      in
      builtins.hasAttr "codex/config.toml" darwinConfig.environment.etc
      && lib.hasInfix "[lsp.servers.tsrs]" codexDefaults
      && !(lib.hasInfix "[lsp.servers.vue]" codexDefaults)
      && !(lib.hasInfix "[lsp.servers.haskell]" codexDefaults)
      && lib.hasInfix "[mcp_servers.fff]" codexDefaults
      && !(lib.hasInfix "@PI_" codexDefaults)
      && !(lib.hasInfix "gpt-5." codexDefaults)
      && !(lib.hasInfix ''
        model = "''
        codexDefaults)
      && !(lib.hasInfix "model_reasoning_effort =" codexDefaults)
    )
    "Darwin should keep Codex machine defaults in /etc without locking the user model choice")

  (helpers.assertTest "darwin-agent-routing-gpt-6-only"
    (
      let
        crush = darwinHome.xdg.configFile."crush/crush.json".text;
        zed = builtins.toJSON darwinHome.programs.zed-editor.userSettings;
        rendered = crush + zed;
      in
      lib.all (model: lib.hasInfix model rendered) [
        "gpt-6-astra"
        "gpt-6-sol"
        "gpt-6-luna"
      ]
      && !(lib.hasInfix "gpt-5." rendered)
    )
    "Darwin Crush and Zed adapters should render only GPT-6 semantic routes")

  # BetterMouse and BetterDisplay self-update via Sparkle in /Applications,
  # so both stay GUI-managed outside Nix (ADR-0011, ADR-0012).
  (helpers.assertTest "darwin-bettermouse-not-nix-managed"
    (
      !(darwinConfig.martin ? mouseDisplay)
      && !(lib.any (p: lib.getName p == "bettermouse")
        darwinConfig.environment.systemPackages)
    )
    "Darwin should not reintroduce BetterMouse as a Nix-managed app")

  (helpers.assertTest "darwin-betterdisplay-not-nix-managed"
    (
      !(darwinConfig.martin ? display)
      && !(lib.any (p: lib.getName p == "betterdisplay")
        darwinConfig.environment.systemPackages)
    )
    "Darwin should not reintroduce BetterDisplay as a Nix-managed app")

  # ADR-0005, ADR-0011, ADR-0012, ADR-0013.
  (helpers.assertTest "darwin-self-updating-gui-apps-not-nix-managed"
    (
      let
        selfUpdating = [ "dropbox" "google-drive" "googledrive" "raycast" "bettermouse" "betterdisplay" ];
        installed = darwinConfig.environment.systemPackages
          ++ darwinConfig.home-manager.users.martinfan.home.packages;
      in
        !(lib.any (p: lib.elem (lib.toLower (lib.getName p)) selfUpdating) installed)
    )
    "Self-updating GUI apps stay GUI-managed outside Nix")

  (helpers.assertTest "darwin-zsh-enabled"
    (
      darwinConfig.programs.zsh.enable == true
      && darwinConfig.programs.zsh.enableGlobalCompInit == false
      && darwinConfig.programs.zsh.enableBashCompletion == false
      && darwinConfig.programs.zsh.promptInit == ""
    )
    "Darwin should enable zsh without duplicate global compinit or promptinit")

  (helpers.assertTest "darwin-security-gatekeeper-not-disabled"
    (
      let
        diskImages = darwinConfig.system.defaults.CustomUserPreferences."com.apple.frameworks.diskimages";
      in
      darwinConfig.system.defaults.LaunchServices.LSQuarantine == true
      && diskImages."skip-verify" == false
      && diskImages."skip-verify-locked" == false
      && diskImages."skip-verify-remote" == false
      && !(lib.hasInfix "spctl --master-disable" darwinConfig.system.activationScripts.postActivation.text)
      && lib.hasInfix "spctl --master-enable" darwinConfig.system.activationScripts.postActivation.text
    )
    "Darwin activation should keep Gatekeeper/quarantine and disk image verification enabled")

  (helpers.assertTest "darwin-application-firewall-hardened"
    (
      darwinConfig.networking.applicationFirewall.enable == true
      && darwinConfig.networking.applicationFirewall.enableStealthMode == true
      && darwinConfig.networking.applicationFirewall.blockAllIncoming == false
    )
    "Darwin application firewall should be enabled with stealth mode")

  (helpers.assertTest "darwin-background-churn-reduced"
    (
      let
        activation = darwinConfig.system.activationScripts.postActivation.text;
        launchdEntries = darwinConfig.martin.darwinBaseline.activationState.launchdDisabledDomains;
        hasLaunchdLabel = label: lib.any (entry: builtins.elem label entry.labels) launchdEntries;
      in
      darwinConfig.martin.backgroundServices.cleanMyMacManualOnly == true
      && hasLaunchdLabel "com.macpaw.CleanMyMac5.HealthMonitor"
      && hasLaunchdLabel "com.macpaw.CleanMyMac5.Agent"
      && lib.hasInfix "/var/db/nix-config" activation
      && lib.hasInfix "background-services-disabled-by-nix" activation
      && lib.hasInfix "com.macpaw.CleanMyMac5.HealthMonitor" activation
      && lib.hasInfix "com.macpaw.CleanMyMac5.Agent" activation
      && lib.hasInfix "launchctl print-disabled" activation
      && lib.hasInfix "managed_before=1" activation
      && lib.hasInfix "grep -Fxq \"$domain\" \"$state_file\"" activation
      && lib.hasInfix "launchctl enable" activation
    )
    "Darwin should keep CleanMyMac background churn out of the baseline with reversible launchd state")

  (helpers.assertTest "darwin-spotlight-dev-tree-exclusions"
    (
      let
        activation = darwinHome.home.activation.spotlightExclusions.data;
        markerEntries = darwinConfig.martin.darwinBaseline.activationState.pathMarkers;
        spotlightMarker = lib.findFirst (marker: marker.name == "spotlightExclusions") null markerEntries;
      in
      darwinConfig.martin.spotlight.enable == true
      && spotlightMarker != null
      && spotlightMarker.enable == true
      && builtins.elem "/Users/${user}/gosh-my-pi" spotlightMarker.paths
      && builtins.elem "/Users/${user}/.codex" spotlightMarker.paths
      && builtins.elem "/Users/${user}/gosh-my-pi" darwinConfig.martin.spotlight.excludedPaths
      && builtins.elem "/Users/${user}/.codex" darwinConfig.martin.spotlight.excludedPaths
      && builtins.elem ".metadata_never_index" darwinHome.programs.git.ignores
      && lib.hasInfix "managed by nix-config martin.spotlight" activation
      && lib.hasInfix "spotlight-exclusions" activation
      && lib.hasInfix "DRY_RUN" activation
      && lib.hasInfix "/usr/bin/grep -Fxq \"$marker_text\" \"$marker\"" activation
      && !(lib.hasInfix "grep -qx" activation)
      && lib.hasInfix "elif [ ! -e \"$marker\" ]" activation
    )
    "Darwin should mark dev/cache trees as user-context reversible Spotlight exclusions without clobbering existing markers")

  (helpers.assertTest "darwin-health-check-launch-agent"
    (
      darwinConfig.martin.healthCheck.enable == true
      && builtins.hasAttr "macos-health-report" darwinHome.launchd.agents
      && darwinHome.launchd.agents.macos-health-report.config.RunAtLoad == true
      && darwinHome.launchd.agents.macos-health-report.config.StartCalendarInterval.Hour == 9
      && darwinHome.launchd.agents.macos-health-report.config.StartCalendarInterval.Minute == 15
      && lib.hasSuffix "/Library/Logs/nix-managed-health/launchd.stdout.log" darwinHome.launchd.agents.macos-health-report.config.StandardOutPath
      && lib.hasSuffix "/Library/Logs/nix-managed-health/launchd.stderr.log" darwinHome.launchd.agents.macos-health-report.config.StandardErrorPath
      && lib.hasInfix "nix-managed-health" darwinConfig.system.activationScripts.postActivation.text
    )
    "Darwin should install the daily macOS health report LaunchAgent")

  (helpers.assertTest "darwin-starship-enabled"
    (darwinHome.programs.starship.enable == true)
    "Darwin Home Manager should enable the migrated Starship prompt")

  (helpers.assertTest "darwin-starship-glass-chip-layout"
    (
      let
        settings = darwinHome.programs.starship.settings;
      in
      lib.hasPrefix "$directory" settings.format
      && !(lib.hasInfix "\${custom.shell_name}" settings.format)
      && lib.hasInfix "$directory\${custom.directory_end}\${custom.git_branch}\${custom.jj}" settings.format
      && !(lib.hasInfix "$git_status" settings.format)
      && settings.right_format == "$nix_shell$time"
      && lib.hasInfix "$line_break$character" settings.format
      && lib.hasInfix "" settings.directory.format
    )
    "Darwin Starship config should expose the compact transparent chip layout")

  (helpers.assertTest "darwin-starship-jj-direct-custom"
    (
      let jj = darwinHome.programs.starship.settings.custom.jj;
      in
      jj.when == true
      && lib.hasInfix "exec jj log --ignore-working-copy" jj.command
      && !(lib.hasInfix "jj root" jj.command)
      && !(lib.hasInfix "jj-starship" jj.command)
    )
    "Darwin Starship Jujutsu prompt should call jj directly, not jj-starship")

  (helpers.assertTest "darwin-starship-git-branch-hidden-in-jj"
    (
      let
        settings = darwinHome.programs.starship.settings;
        git = settings.custom.git_branch;
      in
      settings.git_branch.disabled == true
      && settings.git_status.disabled == true
      && settings.python.disabled == true
      && settings.nodejs.disabled == true
      && settings.command_timeout >= 2000
      && git.when == true
      && git.require_repo == true
      && git.shell == [ "/bin/sh" ]
      && darwinHome.home.sessionVariables.STARSHIP_LOG == "error"
      && lib.hasInfix ''[ -e "$d/.jj" ] && exit 1'' git.command
      && lib.hasInfix "git --no-optional-locks status --porcelain=v2 --branch -uno" git.command
    )
    "Darwin Starship Git branch chip should be hidden inside Jujutsu repos")

  (helpers.assertTest "darwin-direnv-bypasses-iets"
    (
      let
        stdlib = builtins.unsafeDiscardStringContext darwinHome.programs.direnv.stdlib;
      in
      darwinHome.xdg.configFile ? "direnv/direnvrc"
      && lib.hasInfix "/bin/nix --no-warn-dirty" stdlib
      && !(lib.hasInfix "iets-classic" stdlib)
    )
    "Darwin direnv stdlib should route nix-direnv through real nix instead of iets")

  # skhd's CGEventTap conflicts with BetterMouse on this host, so keep the
  # daemon off unless explicitly flipped in both host config and test.
  (helpers.assertTest "darwin-skhd-disabled-for-bettermouse"
    (
      darwinConfig.martin.skhd.enable == false
      && darwinConfig.services.skhd.enable == false
    )
    "Darwin should keep skhd off so its event tap cannot conflict with BetterMouse")

  (helpers.assertTest "darwin-hammerspoon-installed"
    (
      darwinConfig.martin.hammerspoon.enable == true
      && hasPackage "hammerspoon" darwinConfig.environment.systemPackages
    )
    "Darwin system packages should include Hammerspoon for rich macOS automation")

  (helpers.assertTest "darwin-hammerspoon-config"
    (
      builtins.hasAttr ".hammerspoon/init.lua" darwinHome.home.file
      && lib.hasInfix "hs.pathwatcher.new" darwinHome.home.file.".hammerspoon/init.lua".text
      && lib.hasInfix "_G.martin" darwinHome.home.file.".hammerspoon/init.lua".text
    )
    "Darwin Home Manager should own the Hammerspoon init.lua")

  # Forcing home.file triggers agent-skills IFD on the host platform, so check
  # the shared jj skill wiring on the native Darwin config.
  (helpers.assertTest "darwin-installs-jj-skill"
    (
      darwinHome.home.file ? ".claude/skills/jj"
      && darwinHome.home.file ? ".agents/skills/jj"
      && darwinHome.home.file ? ".config/crush/skills/jj"
      && darwinHome.home.file ? ".config/opencode/skills/jj"
      && !(darwinHome.home.file ? ".factory/skills/jj")
      && darwinHome.home.file ? ".pi/agent/skills/jj"
    )
    "Darwin should install the locally-authored jj skill into the picker dirs")

  (helpers.assertTest "darwin-brew-default-disabled"
    (darwinConfig.martin.brew.homebrew.enable == false)
    "Homebrew emergency scaffold should remain disabled by default")

  (helpers.assertTest "darwin-has-sourcegraph-amp"
    (hasPackage "sourcegraph-amp" darwinHome.home.packages)
    "Darwin Home Manager packages should include sourcegraph-amp")

  (helpers.assertTest "darwin-has-crush"
    (hasPackage "crush" darwinHome.home.packages)
    "Darwin Home Manager packages should include Crush from Charm's NUR repo")

  (helpers.assertTest "darwin-has-oh-my-pi"
    (!darwinHome.martin.piOmp.enable || hasPackage "oh-my-pi" darwinHome.home.packages)
    "Darwin Home Manager packages should include oh-my-pi when martin.piOmp.enable is set")

  (helpers.assertTest "darwin-has-uv"
    (hasPackage "uv-bin" darwinHome.home.packages)
    "Darwin Home Manager packages should include the official uv release for Python package management")

  (helpers.assertTest "darwin-excludes-drafts-mcp-from-claude"
    (
      !(lib.hasInfix "drafts-mcp-server" darwinHome.home.activation.claudeMcp.data)
      && lib.hasInfix "drafts" darwinHome.home.activation.claudeMcp.data
    )
    "Darwin Home Manager should remove Drafts MCP from Claude instead of registering it")

  (helpers.assertTest "darwin-claude-mcp-only-fff"
    (
      let
        data = darwinHome.home.activation.claudeMcp.data;
      in
      lib.hasInfix "registerMcp fff" data
      && lib.hasInfix "fff-mcp" data
      && !(lib.hasInfix "drafts-mcp-server" data)
      && !(lib.hasInfix "vesalius-bin" data)
      && !(lib.hasInfix "bin/codedb" data)
      && lib.hasInfix "codedb" data
      && lib.hasInfix "vesalius" data
    )
    "Darwin Home Manager should register only fff-mcp in global Claude MCP and remove drafts, codedb, and vesalius")

  (helpers.assertTest "darwin-zed-uses-zed-nightly-bin"
    (
      darwinHome.programs.zed-editor.enable == true
      && lib.getName darwinHome.programs.zed-editor.package == "zed-nightly-bin"
    )
    "Darwin Home Manager should pin Zed to the prebuilt nightly binary")

  (helpers.assertTest "darwin-zed-settings-force-managed"
    (darwinHome.xdg.configFile."zed/settings.json".force == true)
    "Darwin Home Manager should force-manage Zed settings so an equivalent regular file cannot block activation")

  (helpers.assertTest "darwin-no-vendored-gemini-cli"
    (
      !(hasPackage "gemini-cli-preview" darwinConfig.environment.systemPackages)
      && !(hasPackage "gemini-cli-preview" darwinHome.home.packages)
      && !(darwinHome.home.sessionVariables ? GOOGLE_API_KEY)
      && !(darwinHome.programs.zsh.shellAliases ? gy)
    )
    "Darwin should not vendor gemini-cli-preview or expose GOOGLE_API_KEY / gy")

  (helpers.assertTest "darwin-antigravity-search"
    (
      let
        activation = darwinHome.home.activation.antigravityMcp.data;
      in
      lib.all (name: lib.hasInfix name activation) [
        "fff-mcp"
        "multi_grep"
        "find_files"
        "codedb_context"
        "vesalius-mcp"
        "usages"
      ]
    )
    "Antigravity should seed FFF, CodeDB and Vesalius search tools")

  (helpers.assertTest "darwin-no-global-exa-mcp"
    (
      !(lib.hasInfix "exa" darwinHome.home.activation.claudeMcp.data)
      && !(lib.hasInfix "exa" darwinConfig.environment.etc."codex/config.toml".text)
      && !(lib.hasInfix "exa" darwinHome.home.activation.antigravityMcp.data)
      && builtins.pathExists ../../../templates/mcp/code-context.mcp.json
    )
    "Exa code-context MCP must stay per-project, never in global Claude, Codex, or Antigravity configs")

  (helpers.assertTest "darwin-nix-store-and-builder-defaults"
    (
      !(darwinConfig.nix.settings.auto-optimise-store or false)
      && darwinConfig.nix.optimise.automatic == true
      && darwinConfig.nix.settings.keep-outputs == true
      && darwinConfig.nix.settings.keep-derivations == true
      && darwinConfig.martin.linuxBuilder.enable == false
    )
    "Darwin must disable auto-optimise-store, keep dev-shell GC roots, schedule optimise, and leave linuxBuilder off")

  (helpers.assertTest "darwin-mbx-not-nix-managed"
    (
      !(hasPackage "mbx" darwinConfig.environment.systemPackages)
      && !(hasPackage "mbx" darwinHome.home.packages)
    )
    "mbx must stay mise-managed outside Nix packages")
]
