# BetterMouse is GUI-managed, not Nix-managed

Status: accepted

BetterMouse requires macOS Accessibility and Input Monitoring permissions and ships Sparkle auto-updates enabled by default. When Nix managed `BetterMouse.app`, Sparkle updated `/Applications/BetterMouse.app` in place past the Nix pin, LaunchServices launched the `/Applications/Nix Apps/BetterMouse.app` copy, and macOS stamped the kernel `com.apple.macl` xattr on the store bundle so `nix.gc` could not delete it. BetterMouse stays GUI-managed outside Nix.

## Considered options

- **Keep Nix-copying `BetterMouse.app` and disable Sparkle.** Rejected: requires scraping an unstable WordPress RSS feed and re-granting macOS Accessibility permissions whenever the bundle changes.
- **Symlink `BetterMouse.app` directly from `/nix/store`.** Rejected: granting Accessibility to a store path stamps `com.apple.macl` on the store bundle so even root cannot delete it.
- **Manage BetterMouse through its own GUI and Sparkle updater (chosen).** Preserves macOS Accessibility grants across updates and keeps `com.apple.macl` out of `/nix/store`.

## Consequences and trade-offs

- Nix leaves `/Applications/BetterMouse.app` and `bm_cfg.plist` unmanaged; the operator installs BetterMouse manually on a new Mac.
- If an old `/Applications/Nix Apps/BetterMouse.app` bundle blocks garbage collection, clear its xattr once with `sudo xattr -rc "/Applications/Nix Apps/BetterMouse.app"`.
- **Reversal trigger:** Revisit only if macOS TCC decouples Accessibility grants from mutable app paths and stops stamping `com.apple.macl` on store bundles.
