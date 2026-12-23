#!/bin/bash
STATUSLINE=${1:?usage: statusline-test.sh STATUSLINE}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export HOME="$tmp" GIT_CONFIG_NOSYSTEM=1
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@example.com GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@example.com
fail=0; n=0
expect() {
  label=$1; got=$2; want=$3; n=$((n + 1))
  [ "$got" = "$want" ] || { fail=$((fail + 1)); printf 'FAIL %s:\n  want %q\n  got  %q\n' "$label" "$want" "$got"; }
}
show() { printf '%s' "$1" | "$STATUSLINE"; }
branch() { show "{\"workspace\":{\"current_dir\":\"$1\"}}"; }

off=$'\033[0m' dim=$'\033[2m' green=$'\033[32m' yellow=$'\033[33m' red=$'\033[31m' magenta=$'\033[35m'
empty="  ${dim}░░░░░░░░░░${off} ${dim}–%${off}"
half="  ${green}█████${dim}░░░░░${off} ${green}"

expect "no data" "$(show '{}')" "$empty"
expect "half full, fraction dropped" "$(show '{"context_window":{"used_percentage":45.9}}')" "${half}45%${off}"
expect "yellow from six cells" "$(show '{"context_window":{"used_percentage":55}}')" "  ${yellow}██████${dim}░░░░${off} ${yellow}55%${off}"
expect "red from eight cells" "$(show '{"context_window":{"used_percentage":75}}')" "  ${red}████████${dim}░░${off} ${red}75%${off}"
expect "bar stops at ten cells" "$(show '{"context_window":{"used_percentage":140}}')" "  ${red}██████████${dim}${off} ${red}140%${off}"
expect "zero cost hidden" "$(show '{"cost":{"total_cost_usd":0}}')" "$empty"
expect "small cost" "$(show '{"cost":{"total_cost_usd":0.004}}')" "$empty ${dim}|${off} ${dim}<\$0.01${off}"
expect "rounded cost" "$(show '{"cost":{"total_cost_usd":12.345678}}')" "$empty ${dim}|${off} ${dim}\$12.35${off}"
show '{"context_window":{"used_percentage":"lots"}}' >/dev/null
expect "bad percentage fails" "$?" 1
show 'not json' >/dev/null
expect "bad input fails" "$?" 1

expect "outside a repository" "$(branch "$tmp")" "$empty"
expect "missing directory" "$(branch "$tmp/gone")" "$empty"
repo="$tmp/repo"
git init -q -b main "$repo"
expect "branch without commits" "$(branch "$repo")" "$empty"
git -C "$repo" commit -q --allow-empty -m one
mkdir -p "$repo/a/b"
expect "branch from a subdirectory" "$(branch "$repo/a/b")" "${magenta}main${off}$empty"
expect "cwd when workspace is absent" "$(show "{\"cwd\":\"$repo\"}")" "${magenta}main${off}$empty"
git -C "$repo" worktree add -q -b feat/x "$tmp/tree"
expect "worktree" "$(branch "$tmp/tree")" "${magenta}feat/x${off}$empty"
git -C "$repo" pack-refs --all
expect "packed refs" "$(branch "$repo")" "${magenta}main${off}$empty"
git -C "$repo" tag main
expect "tag with the branch's name" "$(branch "$repo")" "${magenta}heads/main${off}$empty"
git -C "$repo" checkout -q --detach
expect "detached" "$(branch "$repo")" "${magenta}HEAD${off}$empty"

echo "statusline-test: $((n - fail))/$n passed"
[ "$fail" -eq 0 ]
