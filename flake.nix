{
  description = "Martin's cross-platform Nix config: active nix-darwin Mac with Linux scaffolds";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";

    darwin = {
      url = "github:nix-darwin/nix-darwin";
      inputs.nixpkgs.follows = "nixpkgs";
    };

    home-manager = {
      url = "github:nix-community/home-manager";
      inputs.nixpkgs.follows = "nixpkgs";
    };

    # Charm's own repo, not the NUR aggregate, which pins it as a GitHub .zip that iets cannot unpack.
    charm-nur = {
      url = "github:charmbracelet/nur";
      flake = false;
    };

    claude-code = {
      url = "github:sadjow/claude-code-nix";
      inputs.nixpkgs.follows = "nixpkgs";
    };

    rust-overlay = {
      url = "github:oxalica/rust-overlay";
      inputs.nixpkgs.follows = "nixpkgs";
    };

    agent-skills = {
      url = "github:Kyure-A/agent-skills-nix/master";
      inputs.nixpkgs.follows = "nixpkgs";
    };

    dotfiles = {
      url = "github:fpcMotif/dotfiles";
      flake = false;
    };

    antithesis-skills = {
      url = "github:antithesishq/antithesis-skills/75bba77a1412e4eec65519a6d681b46bd532b3c7";
      flake = false;
    };

    anthropic-skills = {
      url = "github:anthropics/skills/c82f95bc9d46711013adb11f692bcd915f559ce0";
      flake = false;
    };

    mattpocock-skills = {
      url = "github:mattpocock/skills/main";
      flake = false;
    };

    effect-ts-skills = {
      url = "github:Effect-TS/skills/main";
      flake = false;
    };

    better-github-skill = {
      url = "github:AVGVSTVS96/better-github-skill";
      flake = false;
    };

    auto-optimize = {
      url = "github:fpcMotif/auto-optimize/macos-jj-port";
      flake = false;
    };

    interfaces-skills = {
      url = "github:jakubkrehel/skills/main";
      flake = false;
    };

    pstack-claude = {
      url = "github:michael-denyer/pstack-claude";
      flake = false;
    };

    ub-mode = {
      url = "github:unclebob/ub-mode";
      flake = false;
    };

    impeccable = {
      url = "github:pbakaus/impeccable";
      flake = false;
    };

    addy-agent-skills = {
      url = "github:addyosmani/agent-skills";
      flake = false;
    };

    # The trait engine behind the traits CLI and the jev-traits mod. Pinned by
    # rev so the node_modules hash in pkgs/traits.nix stays valid.
    traits = {
      url = "github:fpcMotif/traits/b5535d3936adb204afcc383c4e9f36be0f1821bd";
      flake = false;
    };

    # iets, a Rust Nix client, under the classic nix names on the Mac
    # (modules/home/iets.nix). Pinned by rev so pkgs/iets/host-system.patch
    # applies. No nixpkgs follows: its crane build stays as upstream tests it.
    iets.url = "github:numtide/iets";

    secure-enclave-key.url = "github:x-ryoppippi/secure-enclave-key";
    obelisk.url = "github:tommy0103/obelisk";
  };

  outputs = inputs@{ self, nixpkgs, ... }:
    let
      inherit (nixpkgs) lib;
      systemUser = "martinfan";

      supportedSystems = [
        "aarch64-darwin"
        "x86_64-linux"
        "aarch64-linux"
      ];

      checkSystems = [
        "aarch64-darwin"
        "x86_64-linux"
      ];

      linuxSystems = [
        "x86_64-linux"
        "aarch64-linux"
      ];

      hostDefinitions = {
        f = {
          system = "aarch64-darwin";
          target = "darwin";
          hostModule = ./hosts/darwin;
        };

        x230 = {
          system = "x86_64-linux";
          target = "nixos";
          hostModule = ./hosts/x230;
        };

        vm-aarch64-utm = {
          system = "aarch64-linux";
          target = "nixos";
          hostModule = ./hosts/vm-aarch64-utm;
        };
      };

      repoOverlays = import ./lib/overlays.nix { inherit inputs; };
      overlays = repoOverlays.all;

      mkSystem = import ./lib/mkSystem.nix {
        inherit inputs overlays;
      };

      mkConfiguredSystem = hostname: host:
        mkSystem {
          inherit hostname;
          user = systemUser;
          inherit (host) system hostModule;
        };

      hostsFor = target:
        builtins.mapAttrs mkConfiguredSystem
          (lib.filterAttrs (_: host: host.target == target) hostDefinitions);

      pkgsFor = s:
        import nixpkgs {
          system = s;
          inherit overlays;
          config.allowUnfree = true;
        };

      legacyPackagesFor = s:
        let
          pkgs = pkgsFor s;
        in
        {
          crush = pkgs.martin.crush;
          # Overlay override of nixpkgs' codex; exposed so update-codex.sh can build it.
          inherit (pkgs) codex martin typescript;
        };
    in
    {
      darwinConfigurations = hostsFor "darwin";
      nixosConfigurations = hostsFor "nixos";

      # The repo's own overlay (pkgs.martin.* and friends), reusable by other
      # flakes without re-importing ./pkgs by path.
      overlays.default = repoOverlays.default;

      legacyPackages = lib.genAttrs supportedSystems legacyPackagesFor;

      # Reproducible OCI dev container, Linux-only by nature. Build it on the
      # Mac via martin.linuxBuilder (modules/darwin/linux-builder.nix) or on a
      # Linux machine/CI, then load with `docker load < result`.
      packages = lib.genAttrs linuxSystems (s: {
        dev-container = (pkgsFor s).callPackage ./pkgs/dev-container.nix { };
      });

      # Repo dev shell: `nix develop` (or direnv via the root .envrc) provides
      # the pinned maintainer toolchain: just, formatter, and the Nix linters
      # `just lint` runs.
      devShells = lib.genAttrs supportedSystems (s:
        let
          pkgs = pkgsFor s;
        in
        {
          default = pkgs.mkShellNoCC {
            packages = [
              pkgs.just
              pkgs.nix-unit
              pkgs.nixpkgs-fmt
              pkgs.statix
              pkgs.deadnix
              pkgs.shellcheck
              pkgs.martin.arbitre-bin
              pkgs.martin.doc-lock
            ];
          };
        });

      # Seed for per-project pinned dev environments:
      #   nix flake init -t <this-flake>#dev-shell
      templates = {
        dev-shell = {
          path = ./templates/dev-shell;
          description = "Pinned per-project dev shell (flake devShell + direnv .envrc)";
        };
        default = self.templates.dev-shell;
      };

      formatter = lib.genAttrs supportedSystems (s:
        let
          pkgs = nixpkgs.legacyPackages.${s};
        in
        pkgs.writeShellScriptBin "nixpkgs-fmt" ''
          has_file=0
          for arg in "$@"; do
            if [[ "$arg" != -* ]]; then
              has_file=1
              break
            fi
          done
          if [ "$has_file" -eq 0 ]; then
            exec ${pkgs.nixpkgs-fmt}/bin/nixpkgs-fmt "$@" .
          else
            exec ${pkgs.nixpkgs-fmt}/bin/nixpkgs-fmt "$@"
          fi
        '');

      checks = lib.genAttrs checkSystems (s:
        import ./tests {
          inherit inputs self;
          system = s;
        }
      );
    };
}
