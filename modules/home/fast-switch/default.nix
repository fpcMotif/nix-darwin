{ config, lib, pkgs, ... }:

let
  builder = pkgs.runCommandCC "home-files-builder" { } ''
    mkdir -p $out/bin
    $CC -O2 -Wall -Wextra -Werror -std=c11 -o $out/bin/home-files-builder ${./home-files-builder.c}
  '';

  entries = lib.lists.sortOn (file: lib.stringLength file.target)
    (lib.filter (file: file.enable) (lib.attrValues config.home.file));

  manifestLines = file: [
    "${config.lib.file.sourceStorePath file}"
    file.target
    (if file.executable == null then "inherit" else toString file.executable)
    (toString file.recursive)
    (toString file.ignorelinks)
  ];

  manifest = lib.concatMapStrings
    (file:
      assert lib.assertMsg (lib.all (line: !(lib.hasInfix "\n" line)) (manifestLines file))
        "home.file.\"${file.target}\": a newline in the source or target path is unsupported";
      lib.concatMapStrings (line: line + "\n") (manifestLines file))
    entries;

  fastHomeFiles = pkgs.runCommandLocal "home-manager-files"
    {
      inherit manifest;
      passAsFile = [ "manifest" ];
    } ''
    ${builder}/bin/home-files-builder "$out" ${lib.escapeShellArg config.home.fileOverlapResolution} \
      ${pkgs.lndir}/bin/lndir "$manifestPath"
  '';
in
{
  options.home-files = lib.mkOption {
    apply = upstream: fastHomeFiles // { inherit upstream; };
  };

  options.home.activationPackage = lib.mkOption {
    apply = generation: generation.overrideAttrs (_: { allowSubstitutes = false; });
  };
}
