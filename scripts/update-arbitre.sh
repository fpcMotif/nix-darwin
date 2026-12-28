#!/usr/bin/env bash
. "$(dirname "$0")/lib/auto-update.sh"
cd "$(au_repo_root)"

latest=$(au_latest_github_release jdx/arbitre)
base="https://github.com/jdx/arbitre/releases/download/v${latest}"

assets=()
for target in darwin_arm64 linux_arm64 linux_amd64; do
  assets+=(--asset "${base}/arbitre_${latest}_${target}.tar.gz" "target = \"${target}\";")
done

au_bump_release --name arbitre --file pkgs/arbitre-bin.nix --version "$latest" \
  --attr .#martin.arbitre-bin "${assets[@]}"
au_inplace_sed mise.toml -e "s|^\"github:jdx/arbitre\" = .*|\"github:jdx/arbitre\" = \"${latest}\"|"
