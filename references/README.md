# Reference Nix configurations

External sample repositories kept for study only. They are **not flake inputs** and are excluded from builds and Nix lints.

- `nix-config-kyura/` — cross-platform nix-darwin/NixOS/Home Manager examples.
- `nixos-config-mitchellh/` — `mkSystem` composition and Linux/VM scaffolding examples.
- `agent-skills-nix-master/` — upstream Agent Skills Nix reference.

Live configuration lives at root (`flake.nix`, `hosts/`, `modules/`, `pkgs/`, `lib/`). Live skill ownership is in `modules/home/skill-bundle.nix` and `modules/home/skill-placement.nix`.
