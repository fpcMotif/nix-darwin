{ inputs, lib, pkgs, currentSystemUser, ... }:

let
  duti = lib.getExe pkgs.duti;
  iina = "com.colliderli.iina";
  canary = "com.google.Chrome.canary";
  browserSchemes = [
    "http"
    "https"
  ];
  browserExtensions = [
    "html"
    "htm"
    "shtml"
    "xhtml"
  ];
  # Omit .ts so TypeScript source files keep opening in the editor.
  videoExtensions = [
    "mp4"
    "m4v"
    "mov"
    "qt"
    "avi"
    "wmv"
    "flv"
    "webm"
    "mkv"
    "mpg"
    "mpeg"
    "mpeg4"
    "m2v"
    "m2ts"
    "mts"
    "3gp"
    "3g2"
    "ogv"
    "ogm"
    "vob"
    "asf"
    "rm"
    "rmvb"
    "divx"
    "dv"
  ];
in
{
  # macOS and app updates reset video UTIs to QuickTime Player.
  home-manager.users.${currentSystemUser}.home.activation.defaultApps = inputs.home-manager.lib.hm.dag.entryAfter [ "writeBoundary" ] ''
    defaultAppsLackingHandler() {
      local bundle="$1" kind="$2" item
      shift 2
      for item in "$@"; do
        (
          if [ "$kind" = extension ]; then
            current="$(${duti} -x "$item" 2>/dev/null | ${pkgs.coreutils}/bin/tail -n 1)"
          else
            current="$(${duti} -d "$item" 2>/dev/null)"
          fi
          [ "$current" = "$bundle" ] || printf '%s\n' "$item"
        ) &
      done
      wait
    }
    # `duti -s` talks to LaunchServices/cfprefsd; firing calls back-to-back with
    # no gap silently drops all but the first few writes, so pace the loop.
    defaultAppsSet() {
      local bundle="$1" kind="$2" item
      shift 2
      for item in "$@"; do
        case "$kind" in
          extension) ${duti} -s "$bundle" ".$item" all >/dev/null 2>&1 || true ;;
          uti) ${duti} -s "$bundle" "$item" all >/dev/null 2>&1 || true ;;
          scheme) ${duti} -s "$bundle" "$item" >/dev/null 2>&1 || true ;;
        esac
        sleep 0.15
      done
    }
    defaultAppsEnsure() {
      local label="$1" bundle="$2" kind="$3" lacking
      shift 3
      mapfile -t lacking < <(defaultAppsLackingHandler "$bundle" "$kind" "$@")
      if [ "''${#lacking[@]}" -gt 0 ]; then
        echo "[default-apps] setting $label for ''${lacking[*]}"
        defaultAppsSet "$bundle" "$kind" "''${lacking[@]}"
      fi
    }
    defaultAppsEnsure "IINA as default video player" ${iina} extension ${lib.escapeShellArgs videoExtensions}
    defaultAppsEnsure "IINA as default video player" ${iina} uti public.movie
    defaultAppsEnsure "Chrome Canary as default browser" ${canary} scheme ${lib.escapeShellArgs browserSchemes}
    defaultAppsEnsure "Chrome Canary as default browser" ${canary} extension ${lib.escapeShellArgs browserExtensions}
    defaultAppsEnsure "Chrome Canary as default browser" ${canary} uti public.html public.xhtml
  '';
}
