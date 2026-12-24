{ config
, lib
, pkgs
, currentSystemUser
, ...
}:

let
  cfg = config.martin.fonts;

  sfPro = pkgs.runCommandLocal "sf-pro" { } ''
    fonts="${pkgs.martin.sf-symbols}/share/fonts/truetype"
    mkdir -p "$out/share/fonts/opentype"
    cp "$fonts"/SF-Pro-Text-*.otf "$fonts"/SF-Pro-Display-*.otf "$fonts"/SFSymbolsFallback.otf \
      "$out/share/fonts/opentype/"
  '';

  linkPackage =
    pkg:
    let
      pkgName = pkg.pname or pkg.name or (builtins.baseNameOf (toString pkg));
    in
    ''
      link_font_pkg ${lib.escapeShellArg pkgName} ${lib.escapeShellArg "${pkg}"}
    '';
in
{
  options.martin.fonts = {
    enable = lib.mkEnableOption "Martin's curated macOS font bundle (SF Mono, SF Pro, Maple Mono NF, JetBrains Mono, Nerd Fonts, Noto Color Emoji)";
    sfPro.enable = lib.mkEnableOption "SF Pro, extracted from Apple's SF Symbols download" // { default = true; };
  };

  config = lib.mkIf cfg.enable {
    fonts.packages = with pkgs; [
      martin.sf-mono
    ] ++ lib.optional cfg.sfPro.enable sfPro ++ [
      maple-mono.NF
      jetbrains-mono
      nerd-fonts.dejavu-sans-mono
      nerd-fonts.fira-code
      nerd-fonts.roboto-mono
      nerd-fonts.symbols-only
      noto-fonts-color-emoji
    ];

    system.build.fonts = lib.mkForce (
      pkgs.runCommand "fonts" { preferLocalBuild = true; } ''
        fonts_out="$out/Library/Fonts/Nix Fonts"
        mkdir -p "$fonts_out"

        link_font_pkg() {
          local pkg_name="$1"
          local pkg_dir="$2"
          local f rel dest
          while IFS= read -rd "" f; do
            if [ "$f" = "$pkg_dir" ]; then
              rel="$(basename "$f")"
            else
              rel="''${f#"$pkg_dir/"}"
            fi
            dest="$fonts_out/$pkg_name/$rel"
            if [ -e "$dest" ] || [ -L "$dest" ]; then
              echo "font path collision: $dest" >&2
              exit 1
            fi
            mkdir -p "''${dest%/*}"
            ln -s "$f" "$dest"
          done < <(
            find -L "$pkg_dir" \
              -type f \
              -regex '.*\.\(ttf\|ttc\|otf\|dfont\)' \
              -print0
          )
        }

        ${lib.concatMapStringsSep "\n" linkPackage config.fonts.packages}

        (
          cd "$fonts_out"
          find -L . -type f ! -name '.manifest.sha256' -print0 \
            | LC_ALL=C ${pkgs.coreutils}/bin/sort -z \
            | ${pkgs.findutils}/bin/xargs -0 --no-run-if-empty ${pkgs.coreutils}/bin/sha256sum \
            > "$TMPDIR/.manifest.sha256"
          mv "$TMPDIR/.manifest.sha256" "$fonts_out/.manifest.sha256"
        )
      ''
    );

    system.activationScripts.fonts.text = lib.mkForce ''
      printf >&2 'setting up /Library/Fonts/Nix Fonts...\n'

      if /usr/bin/cmp -s \
        "/Library/Fonts/Nix Fonts/.manifest.sha256" \
        "$systemConfig/Library/Fonts/Nix Fonts/.manifest.sha256" 2>/dev/null; then
        printf >&2 '[fonts] /Library/Fonts/Nix Fonts unchanged\n'
      else
        ${lib.getExe pkgs.rsync} \
          --archive \
          --copy-links \
          --checksum \
          --delete-during \
          --delete-missing-args \
          "$systemConfig/Library/Fonts/Nix Fonts" \
          '/Library/Fonts/'

        echo "[fonts] Nix fonts updated; restart running Chromium/Electron apps if glyphs break" >&2
        user_uid="$(/usr/bin/id -u ${lib.escapeShellArg currentSystemUser} 2>/dev/null || true)"
        if [ -n "$user_uid" ]; then
          /bin/launchctl asuser "$user_uid" /usr/bin/osascript -e 'display notification "Nix fonts updated. Restart Chromium or Electron apps if glyphs look broken." with title "nix-darwin fonts"' >/dev/null 2>&1 || true
        fi
      fi
    '';
  };
}
