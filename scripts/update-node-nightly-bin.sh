#!/usr/bin/env bash
. "$(dirname "$0")/lib/auto-update.sh"
cd "$(au_repo_root)"

latest=$(au_http_get https://nodejs.org/download/nightly/index.json \
           | jq -r 'first(.[] | select(.files | index("osx-arm64-tar")) | .version) // ""')
[[ $latest =~ ^v[0-9]+\.[0-9]+\.[0-9]+-nightly[0-9]{8}[0-9a-f]+$ ]] || {
  echo "node-nightly: unexpected nightly version '$latest'" >&2
  exit 1
}
latest=${latest#v}

au_bump_release --name node-nightly --file pkgs/node-nightly-bin.nix --version "$latest" \
  --attr .#legacyPackages.aarch64-darwin.martin.node-nightly-bin \
  --asset "https://nodejs.org/download/nightly/v${latest}/node-v${latest}-darwin-arm64.tar.xz" '"aarch64-darwin"'
