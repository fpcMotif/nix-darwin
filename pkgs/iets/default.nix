{ pkgs, iets, nix }:

iets.lib.mkClassic pkgs iets.packages.${pkgs.stdenv.hostPlatform.system}.default nix
