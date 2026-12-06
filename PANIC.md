# PANIC: recovering a broken build or switch

Roll back a clean bad activation with `sudo darwin-rebuild --rollback` or `sudo darwin-rebuild --switch-generation <N>`. Override one flake input with `--override-input <name> <url>`.

## 1. Stale `/etc/nix/nix.conf` 502s every switch

`sudo darwin-rebuild` strips `NIX_CONFIG` from `.envrc`, so root's Nix reads the old `/etc/nix/nix.conf` and hits the dead cache before activation rewrites it. Override substituters for one switch:

```bash
sudo darwin-rebuild switch --flake . --fallback \
  --option substituters 'https://cache.nixos.org' \
  --option trusted-public-keys 'cache.nixos.org-1:6NCHdD59X431o0gWypbMrAURkbJ16ZPMQFGspcDShjY='
```

## 2. "cannot connect to socket" (daemon booted out)

macOS Background Task Management removed `org.nixos.*` launchd jobs while `/Library/LaunchDaemons` plists and the socket file stay on disk (`test -S` still passes). Confirm in the unified log, then run `just fix-daemon`:

```bash
/usr/bin/log show --last 1d --predicate 'eventMessage CONTAINS "org.nixos.nix-daemon"' --style compact | rg 'removing service|Could not find job'
just fix-daemon
```

If the daemon disappears again after reboot, BTM holds a stored `disallowed` approval (which `launchctl print-disabled system` hides):

```bash
/usr/bin/log show --last 1d --predicate 'subsystem == "com.apple.backgroundtaskmanagement"' --style compact | rg 'registerLaunchItem: found existing item.*org\.nixos'
```

When `disposition=[enabled, disallowed, notified]` appears, re-enable `/Library/LaunchDaemons/org.nixos.*.plist` in **System Settings > General > Login Items & Extensions > Allow in the Background** (SIP blocks scripted writes; reset all approvals with `sudo sfltool resetbtm` if corrupt).

## 3. "hash mismatch in fixed-output derivation"

On a **rolling pin** (`pkgs/sf-mono.nix`, unversioned URL), run `just refresh-rolling` and retry `just switch`. On a **release pin** (versioned URL), verify the upstream release before updating hashes.
