{ inputs, lib, pkgs, ... }:

{
  imports = [ inputs.secure-enclave-key.homeManagerModules.default ];

  programs.secure-enclave-key = {
    enable = pkgs.stdenv.hostPlatform.isDarwin;
    identities.git-signing = {
      keyFile = "~/.ssh/id_enclave_key";
      protection = "none";
      autoEnsure = true;
    };
    signingIdentity = "git-signing";
    signByDefault = true;
  };

  programs.ssh.settings."*".IdentityFile = lib.mkIf pkgs.stdenv.hostPlatform.isDarwin (lib.mkForce [
    "~/.ssh/id_enclave_key"
    "~/.ssh/id_ed25519"
  ]);
}
