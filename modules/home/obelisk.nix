{ inputs, lib, pkgs, ... }:

let
  inherit (pkgs.stdenv.hostPlatform) system;
  obeliskPkgs = inputs.obelisk.packages.${system} or { };
  hasCli = obeliskPkgs ? cli;
  hasSkill = obeliskPkgs ? skill;
  hasApp = pkgs.stdenv.hostPlatform.isDarwin && obeliskPkgs ? app;
  obeliskSkillDir = pkgs.runCommandLocal "obelisk-skill-dir" { } ''
    mkdir -p "$out"
    cp -R "${obeliskPkgs.skill}/share/skills/obelisk/obelisk/." "$out/"
  '';
  lsregister = "/System/Library/Frameworks/CoreServices.framework/Versions/A/Frameworks/LaunchServices.framework/Versions/A/Support/lsregister";
in
{
  home.packages = lib.optional hasCli obeliskPkgs.cli;

  martin.agentSurface.skills = lib.optionalAttrs hasSkill {
    obelisk = {
      source = obeliskSkillDir;
      audience = "pickers";
    };
  };

  home.activation.obeliskApp = lib.mkIf hasApp (lib.hm.dag.entryAfter [ "writeBoundary" ] ''
    obelisk_src="${obeliskPkgs.app}/Applications/Obelisk.app"
    obelisk_dst="/Applications/Obelisk.app"
    obelisk_marker="/Applications/.obelisk.src"

    if [ ! -d "$obelisk_src" ]; then
      echo "[obelisk] WARNING: $obelisk_src not found; skipping /Applications install" >&2
    elif [ "$(readlink "$obelisk_marker" 2>/dev/null)" != "${obeliskPkgs.app}" ]; then
      echo "[obelisk] installing $obelisk_src into /Applications"
      if [ -e "$obelisk_dst" ]; then
        run xattr -rc "$obelisk_dst" 2>/dev/null || true
        run chmod -R u+w "$obelisk_dst" 2>/dev/null || true
      fi
      run rm -rf "$obelisk_dst"
      run cp -R "$obelisk_src" "$obelisk_dst"
      run chmod -R u+w "$obelisk_dst"
      run ln -sfn "${obeliskPkgs.app}" "$obelisk_marker"
      run ${lsregister} -f "$obelisk_dst" || true
    fi
  '');
}
