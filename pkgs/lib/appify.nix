{ lib, stdenvNoCC, makeBinaryWrapper, resvg, libicns, rcodesign, writeText }:

{ pkg
, title
, id
, bin ? (pkg.meta.mainProgram or pkg.pname)
, icon ? (../icons + "/${bin}.svg")
, aliases ? [ ]
, wrap ? null
}:
assert lib.assertMsg (builtins.pathExists icon) "appify: missing icon ${toString icon}";
if !stdenvNoCC.hostPlatform.isDarwin then
  pkg
else
  let
    version = pkg.version or "1.0";
    infoPlist = writeText "${bin}-Info.plist" (lib.generators.toPlist { escape = true; } {
      CFBundleDevelopmentRegion = "en";
      CFBundleDisplayName = title;
      CFBundleExecutable = bin;
      CFBundleIconFile = "AppIcon";
      CFBundleIdentifier = id;
      CFBundleInfoDictionaryVersion = "6.0";
      CFBundleName = title;
      CFBundlePackageType = "APPL";
      CFBundleShortVersionString = version;
      LSBackgroundOnly = true;
      NSHighResolutionCapable = true;
    });
  in
  stdenvNoCC.mkDerivation {
    pname = pkg.pname or pkg.name;
    inherit version;
    dontUnpack = true;
    dontConfigure = true;
    dontBuild = true;
    dontStrip = true;
    dontFixup = true;
    nativeBuildInputs = [ makeBinaryWrapper resvg libicns rcodesign ];

    installPhase = ''
      runHook preInstall
      app="$out/libexec/${title}.app"
      mkdir -p "$out/bin" "$app/Contents/MacOS" "$app/Contents/Resources"

      for s in 16 32 128 256 512; do
        resvg -w "$s" -h "$s" "${icon}" "$TMPDIR/icon_$s.png"
      done
      png2icns "$app/Contents/Resources/AppIcon.icns" "$TMPDIR"/icon_{16,32,128,256,512}.png
      cp "${infoPlist}" "$app/Contents/Info.plist"

      shopt -s dotglob nullglob
      for entry in "${pkg}"/*; do
        base="$(basename "$entry")"
        [ "$base" = "bin" ] || ln -s "$entry" "$out/$base"
      done

      for entry in "${pkg}"/bin/*; do
        base="$(basename "$entry")"
        case "$base" in
          "${bin}"|".${bin}-wrapped"|".${bin}-unwrapped") continue ;;
        esac
        skip=0
        for extra in ${lib.escapeShellArgs aliases}; do
          [ "$base" = "$extra" ] && skip=1
        done
        [ "$skip" -eq 0 ] && ln -s "$entry" "$out/bin/$base"
      done

      real="${pkg}/bin/${bin}"
      [ -e "${pkg}/bin/.${bin}-wrapped" ] && real="${pkg}/bin/.${bin}-wrapped"
      [ -e "${pkg}/bin/.${bin}-unwrapped" ] && real="${pkg}/bin/.${bin}-unwrapped"
      cp -L "$real" "$app/Contents/MacOS/${bin}"
      chmod 0755 "$app/Contents/MacOS/${bin}"
      rcodesign sign "$app"

      ${if wrap != null then ''
        makeBinaryWrapper "$app/Contents/MacOS/${bin}" "$out/bin/${bin}" --inherit-argv0 ${lib.escapeShellArgs wrap}
      '' else ''
        if [ "$real" != "${pkg}/bin/${bin}" ]; then
          cp "${pkg}/bin/${bin}" "$out/bin/${bin}"
          chmod 0755 "$out/bin/${bin}"
          substituteInPlace "$out/bin/${bin}" --replace-fail "$real" "$app/Contents/MacOS/${bin}"
        else
          ln -s "../libexec/${title}.app/Contents/MacOS/${bin}" "$out/bin/${bin}"
        fi
      ''}

      for cmd in ${lib.escapeShellArgs aliases}; do
        ln -s "../libexec/${title}.app/Contents/MacOS/${bin}" "$out/bin/$cmd"
      done
      runHook postInstall
    '';

    passthru = (pkg.passthru or { }) // { unwrapped = pkg; };
    meta = (pkg.meta or { }) // { mainProgram = pkg.meta.mainProgram or bin; };
  }
