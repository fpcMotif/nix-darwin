{ inputs }:

let
  repoPackages = import ../pkgs;

  inputPackages = final: prev: {
    martin = prev.martin // {
      traits = final.callPackage ../pkgs/traits.nix { src = inputs.traits; };
      iets-classic = final.callPackage ../pkgs/iets { inherit (inputs) iets; };
      inherit (import inputs.charm-nur { pkgs = final; }) crush;
    };
  };

  claudeCodeBundle = final: prev: {
    claude-code = final.martin.appify {
      pkg = prev.claude-code;
      title = "cc";
      id = "com.anthropic.claude-code";
      wrap = [
        "--set"
        "DISABLE_AUTOUPDATER"
        "1"
        "--set"
        "DISABLE_INSTALLATION_CHECKS"
        "1"
        "--set"
        "USE_BUILTIN_RIPGREP"
        "0"
        "--prefix"
        "PATH"
        ":"
        (final.lib.makeBinPath [ final.procps final.ripgrep ])
      ];
    };
  };
in
{
  all = [
    inputs.rust-overlay.overlays.default
    repoPackages
    inputPackages
    inputs.claude-code.overlays.default
    claudeCodeBundle
  ];

  default = inputs.nixpkgs.lib.composeManyExtensions [ repoPackages inputPackages ];
}
