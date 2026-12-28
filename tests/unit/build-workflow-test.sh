#!/usr/bin/env bash
set -euo pipefail

workflow=$1
github_dir=$2
mise_toml=$3
arbitre_nix=$4

# A workflow comment can name a check to explain it without running it.
code=$(grep -vE '^\s*#' "$workflow")

# A hand-kept list of checks lets a new check go unrun in both CI jobs.
if printf '%s\n' "$code" | grep -nE 'checks\.[a-z0-9_]+-(darwin|linux)\.[A-Za-z]'; then
  echo "build.yml: must not name individual checks; new ones would go unrun" >&2
  exit 1
fi
for system in x86_64-linux aarch64-darwin; do
  printf '%s\n' "$code" | grep -A1 -F "name: Build every checks.$system" | grep -qF 'run: mise run checks' || {
    echo "build.yml: must build checks.$system with 'mise run checks'" >&2
    exit 1
  }
done
grep -F '".#checks.$system"' "$mise_toml" | grep -qF 'builtins.attrNames' || {
  echo "mise.toml: the checks task must enumerate checks with builtins.attrNames" >&2
  exit 1
}
grep -qF '".#checks.$system.%s\n"' "$mise_toml" || {
  echo "mise.toml: the checks task must build every enumerated check" >&2
  exit 1
}

mise_pin=$(sed -n 's/^"github:jdx\/arbitre" = "\(.*\)"$/\1/p' "$mise_toml")
nix_pin=$(sed -n 's/^ *version = "\(.*\)";$/\1/p' "$arbitre_nix")
if [ -z "$mise_pin" ] || [ "$mise_pin" != "$nix_pin" ]; then
  echo "arbitre: mise.toml pins '$mise_pin' but pkgs/arbitre-bin.nix pins '$nix_pin'" >&2
  exit 1
fi

project=$(mktemp -d)
mkdir "$project/.git"
cp -R "$github_dir" "$project/.github"
cd "$project"
arbitre
