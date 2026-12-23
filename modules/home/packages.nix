{ lib, pkgs, ... }:

let
  inherit (pkgs.stdenv.hostPlatform) isDarwin;

  commonPackages = with pkgs; [
    bat
    fd
    ripgrep
    eza
    fcp
    dust
    # Disk usage TUIs: dua (Rust, interactive delete), ncdu (Zig), erdtree (Rust).
    dua
    ncdu
    erdtree
    tree
    procs
    bottom
    zoxide
    fzf
    ast-grep
    martin.fff-mcp
    git
    delta
    jujutsu
    martin.agent-trace
    martin.calldiff
    martin.gh-repo-facts
    martin.plannotator
    martin.swarm-run
    starship
    tmux
    zsh
    jq
    gh
    just
    # iets shadows nix on the Mac and falls back on nh's flags (--verbose),
    # so nh runs the plain nix.
    (symlinkJoin {
      name = "nh";
      paths = [ nh ];
      nativeBuildInputs = [ makeWrapper ];
      postBuild = "wrapProgram $out/bin/nh --prefix PATH : ${lib.makeBinPath [ nix ]}";
    })
    dix
    rom
    # Omit nixpkgs bun here because martin.bun-canary-bin provides bin/bun on
    # Darwin. _26 is the floor; see scripts/update-flake-inputs.sh.
    (if isDarwin then martin.node-nightly-bin else nodejs-slim_26)
    # Language servers live in ./lsp.nix.
    mkcert
    jwt-cli
    step-cli
    hyperfine
    neovim
    gnupg
    gnused
    shellcheck
    stylua
    martin.rust-toolchain
    cargo-nextest
    # cargo-watch is archived, uncached, and crashes ld.
    bacon
    cargo-edit
    go
    gofumpt
    golangci-lint
    martin.uv-bin
    martin.arbitre-bin
    cmake
    tree-sitter
    wget
    zig
  ];

  darwinPackages = with pkgs; [
    # Xcode stays Apple-managed; these CLIs cover project generation, signing, and CI logs.
    cocoapods
    fastlane
    xcodes
    xcbeautify
    swiftformat
    swiftlint

    # Canary prebuilt replaces nixpkgs bun because bun upgrade cannot write into /nix/store.
    martin.bun-canary-bin
    martin.sourcegraph-amp
    martin.droid
    # Prebuilt release because nixpkgs hunk crashes with SIGKILL on Darwin.
    martin.hunk-bin
    martin.mole
    codex
    martin.crush
    martin.nub
    martin.drafts-mcp-server
    martin.traits
    martin.vesalius-bin
    martin.zerolang-bin
  ];
in
{
  home.packages = commonPackages ++ lib.optionals isDarwin darwinPackages;

  # programs.gh takes over ~/.config/gh/config.yml.
  xdg.dataFile."gh/extensions/gh-stack/gh-stack".source = "${pkgs.gh-stack}/bin/gh-stack";

  programs.bat = {
    enable = true;
    config = {
      theme = "Catppuccin Macchiato";
    };
  };

  programs.eza = {
    enable = true;
    enableZshIntegration = false;
  };

  # Rust tree navigator; the zsh integration adds `br`, which can cd on exit.
  programs.broot = {
    enable = true;
    enableZshIntegration = true;
  };
}
