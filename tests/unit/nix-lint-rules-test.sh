#!/usr/bin/env bash
set -euo pipefail

root=$1

rules=(
  '<nixpkgs>::a second nixpkgs instance: use the module pkgs or an overlay'
  'builtins\.(fetchTarball|fetchurl|fetchGit)\b::an eval-time fetch: use a flake input or pkgs.fetch*'
  '(^|[^.A-Za-z])fetchTarball\b::an eval-time fetch: use a flake input or pkgs.fetch*'
  'mkIf true\b::mkIf true: drop the condition'
  'optionals? true\b::lib.optional true: use the value directly'
  '\bwith lib;::with lib: name each lib function'
)

files=$(find "$root" \( -name references -o -name .git -o -name .jj -o -name node_modules \) -prune \
  -o -type f -name '*.nix' -print)

fail=0
for rule in "${rules[@]}"; do
  pattern=${rule%%::*}
  message=${rule#*::}
  # shellcheck disable=SC2086
  if hits=$(printf '%s\n' $files | xargs grep -HnE "$pattern" | grep -vE '^[^:]+:[0-9]+:\s*#'); then
    printf '%s\n' "$hits" | sed "s|^$root/||; s|\$|  <- $message|" >&2
    fail=1
  fi
done

for dir in modules hosts pkgs lib; do
  [ -d "$root/$dir" ] || continue
  dir_files=$(find "$root/$dir" -type f -name '*.nix' -print)
  [ -n "$dir_files" ] || continue
  # shellcheck disable=SC2086
  if hits=$(printf '%s\n' $dir_files | xargs grep -HnE 'import[[:space:]]+(inputs\.)?nixpkgs\b' | grep -vE '^[^:]+:[0-9]+:[[:space:]]*#'); then
    printf '%s\n' "$hits" | sed "s|^$root/||; s|\$|  <- a second nixpkgs instance: use the module pkgs or an overlay|" >&2
    fail=1
  fi
done

if command -v statix >/dev/null 2>&1; then
  if [ -f "$root/statix.toml" ]; then
    statix check --config "$root/statix.toml" "$root" || fail=1
  else
    statix check "$root" || fail=1
  fi
fi

if command -v deadnix >/dev/null 2>&1; then
  if [ -d "$root/references" ]; then
    deadnix --fail "$root" --exclude "$root/references" || fail=1
  else
    deadnix --fail "$root" || fail=1
  fi
fi

exit "$fail"
