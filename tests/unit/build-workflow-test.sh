#!/usr/bin/env bash
set -euo pipefail

workflow=$1
github_dir=$2

# A workflow comment can name a check to explain it without running it.
code=$(grep -vE '^\s*#' "$workflow")

# A hand-kept list of checks lets a new check go unrun in both CI jobs.
if printf '%s\n' "$code" | grep -nE 'checks\.[a-z0-9_]+-(darwin|linux)\.[A-Za-z]'; then
  echo "build.yml: must not name individual checks; new ones would go unrun" >&2
  exit 1
fi
for system in x86_64-linux aarch64-darwin; do
  printf '%s\n' "$code" | grep -F "'.#checks.$system'" | grep -qF 'builtins.attrNames' || {
    echo "build.yml: must enumerate checks.$system with builtins.attrNames" >&2
    exit 1
  }
  printf '%s\n' "$code" | grep -qF ".#checks.$system.%s" || {
    echo "build.yml: must build every enumerated checks.$system name" >&2
    exit 1
  }
done

project=$(mktemp -d)
mkdir "$project/.git"
cp -R "$github_dir" "$project/.github"
cd "$project"
arbitre
