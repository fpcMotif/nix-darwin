#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  echo "usage: jj-pr-test.sh JJ-PR" >&2
  exit 2
fi
jj_pr=$1

work=$(mktemp -d "${TMPDIR:-/tmp}/jj-pr.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
work=$(cd "$work" && pwd -P)

export HOME=$work/home
export JJ_CONFIG=$work/jj.toml
export GIT_CONFIG_GLOBAL=$work/gitconfig
export JJ_EDITOR=false
export GH_LOG=$work/gh.log
export GH_STATE=$work/gh-state
export GH_REMOTE=$work/remote.git
mkdir -p "$HOME" "$GH_STATE" "$work/bin"
printf '[user]\nname = "Fixture"\nemail = "fixture@example.invalid"\n' >"$JJ_CONFIG"
git config --global init.defaultBranch main
git init -q --bare "$work/remote.git"
git config --global url."file://$work/remote.git".insteadOf https://github.com/acme/widget.git

{
printf '#!%s\n' "$BASH"
cat <<'EOF'
printf '%s\n' "$*" >>"$GH_LOG"
flag() {
  local want=$1
  shift
  while [ "$#" -gt 0 ]; do
    if [ "$1" = "$want" ]; then printf '%s' "$2"; return; fi
    shift
  done
}
key() { printf '%s/%s' "$GH_STATE" "${1//\//_}"; }
merge_now() {
  local name base head_rev
  name=$(cat "$GH_STATE/number-$1")
  base=$(cat "$(key "$name")" 2>/dev/null || echo "main")
  head_rev=$(git --git-dir="$GH_REMOTE" rev-parse -q --verify "refs/heads/$name" || true)
  if [ -n "$head_rev" ]; then
    git --git-dir="$GH_REMOTE" update-ref "refs/heads/$base" "$head_rev"
  fi
  printf '{"status":"merged","details":{"sha":"%s"}}\n' "$head_rev"
}
case "$1 $2" in
  "pr list")
    state=$(key "$(flag --head "$@")")
    if [ -f "$state" ]; then
      printf '[{"url":"https://github.com/acme/widget/pull/%s","baseRefName":"%s"}]\n' \
        "$(flag --head "$@")" "$(cat "$state")"
    else
      echo '[]'
    fi
    ;;
  "pr create")
    head=$(flag --head "$@")
    flag --base "$@" >"$(key "$head")"
    number=$(($(ls "$GH_STATE" | grep -c '^number-') + 1))
    printf '%s' "$head" >"$GH_STATE/number-$number"
    printf '%s' "$number" >"$(key "$head").number"
    echo "https://github.com/acme/widget/pull/$head"
    ;;
  "pr view")
    cat "$(key "$3").number"
    ;;
  "pr edit")
    base=$(flag --base "$@")
    [ -z "$base" ] || printf '%s' "$base" >"$(key "$3")"
    echo "https://github.com/acme/widget/pull/$3"
    ;;
  "api -X")
    number=${4#repos/acme/widget/pulls/}
    number=${number%/merge-async}
    case $(cat "$GH_STATE/merge-mode" 2>/dev/null || echo merged) in
      pending) printf '{"status":"pending","details":{"uuid":"u-%s"}}\n' "$number" ;;
      failed) echo '{"status":"failed","details":{"message":"Merge conflict"}}' ;;
      *) merge_now "$number" ;;
    esac
    ;;
  "api repos/"*)
    merge_now "${2##*/u-}"
    ;;
  "pr checks")
    mode=$(cat "$GH_STATE/checks-mode" 2>/dev/null || echo pass)
    case "$*" in
      *--json*)
        if [ "$mode" = late ] && [ ! -f "$GH_STATE/checks-asked" ]; then
          touch "$GH_STATE/checks-asked"
          checks='[]'
        else
          case "$mode" in
            fail | cancel) bucket=$mode ;;
            *) bucket=pass ;;
          esac
          checks="[{\"name\":\"lint\",\"bucket\":\"skipping\"},{\"name\":\"ci\",\"bucket\":\"$bucket\"}]"
        fi
        jq -r "$(flag -q "$@")" <<<"$checks"
        ;;
      *) [ "$mode" != fail ] ;;
    esac
    ;;
  *) echo "gh stub: unexpected $*" >&2; exit 1 ;;
esac
EOF
} >"$work/bin/gh"
chmod +x "$work/bin/gh"
{
  printf '#!%s\n' "$BASH"
  printf '%s\n' 'printf "%s\n" "$*" >>"$GH_STATE/doc-lock.log"' \
    '[ ! -f "$GH_STATE/doc-lock-refuse" ] || { echo "doc-lock: a.txt gains new or reworded comments:" >&2; exit 1; }'
} >"$work/bin/doc-lock"
chmod +x "$work/bin/doc-lock"
{
  printf '#!%s\n' "$BASH"
  printf '%s\n' 'printf "%s\n" "$*" >>"$GH_STATE/hk.log"' \
    '[ ! -f "$GH_STATE/hk-refuse" ] || { echo "hk: lint failed on a.txt" >&2; exit 1; }'
} >"$work/bin/hk"
chmod +x "$work/bin/hk"
export PATH=$work/bin:$PATH

fail() {
  printf 'FAIL: %s\n' "$1" >&2
  exit 1
}
pass() {
  printf 'ok - %s\n' "$1"
}
expect_output() {
  local log=$1 pattern=$2 message=$3
  grep -qF -- "$pattern" "$log" || { cat "$log" >&2; fail "$message"; }
}
expect_failure() {
  local log=$1
  shift
  if "$@" >"$log" 2>&1; then
    cat "$log" >&2
    fail "expected failure: $*"
  fi
}
j() {
  jj --no-pager --color=never "$@"
}
remote_at() {
  git --git-dir="$work/remote.git" rev-parse -q --verify "refs/heads/$1" || true
}
commit_id() {
  j log -r "$1" --no-graph -T commit_id
}
write() {
  printf '%s\n' "$2" >"$1"
}

repo=$work/repo
j git init --colocate "$repo" >/dev/null 2>&1
cd "$repo"
j git remote add origin https://github.com/acme/widget.git
write base.txt base
j commit -m "chore: base" >/dev/null 2>&1
j git push --named main=@- >/dev/null 2>&1
body=$work/body.md
write "$body" "Body."
write a.txt a
write scratch.txt scratch

expect_failure "$work/out" "$jj_pr" feat/a -F "$body"
expect_output "$work/out" "already in trunk" "uncommitted work in @ is refused"
pass "work still in @ is refused with a hint"

j commit -m "feat(a): add a" a.txt >/dev/null 2>&1
"$jj_pr" feat/a -F "$body" -n >"$work/out" 2>&1
expect_output "$work/out" "base     main" "dry run names trunk as base"
expect_output "$work/out" "title    feat(a): add a" "dry run takes the single commit's subject"
expect_output "$work/out" "note     @ has changes outside this PR" "dry run notes scratch.txt left in @"
[ -z "$(remote_at feat/a)" ] || fail "dry run pushed"
if grep -qv '^pr list' "$GH_LOG"; then fail "dry run called more than gh pr list"; fi
pass "dry run prints the plan and pushes nothing"

touch "$GH_STATE/doc-lock-refuse"
expect_failure "$work/out" "$jj_pr" feat/a -F "$body"
rm "$GH_STATE/doc-lock-refuse"
expect_output "$work/out" "gains new or reworded comments" "the doc-lock refusal is not shown"
expect_output "$work/out" "nothing was pushed" "the doc-lock refusal does not say the push stopped"
[ -z "$(remote_at feat/a)" ] || fail "pushed past a doc-lock refusal"
pass "a doc-lock refusal stops the push"

touch "$GH_STATE/hk-refuse" hk.pkl
expect_failure "$work/out" "$jj_pr" feat/a -F "$body"
rm "$GH_STATE/hk-refuse" hk.pkl
expect_output "$work/out" "lint failed on a.txt" "the hk failure is not shown"
expect_output "$work/out" "nothing was pushed" "the hk failure does not say the push stopped"
expect_output "$GH_STATE/hk.log" "check --cd $repo --stash none --from-ref $(commit_id main) --to-ref $(commit_id @-)" \
  "hk did not check main..feat/a"
[ -z "$(remote_at feat/a)" ] || fail "pushed past an hk failure"
pass "an hk check failure stops the push"

rm "$GH_STATE/hk.log"
"$jj_pr" feat/a -F "$body" >"$work/out" 2>&1
[ ! -f "$GH_STATE/hk.log" ] || fail "ran hk in a repo without hk.pkl"
expect_output "$GH_STATE/doc-lock.log" "range $(commit_id main) $(commit_id feat/a)" "doc-lock did not check main..feat/a"
[ "$(remote_at feat/a)" = "$(commit_id feat/a)" ] || fail "feat/a not pushed"
expect_output "$GH_LOG" "pr create -R acme/widget --head feat/a --base main --title feat(a): add a --body-file $body" \
  "gh pr create got the wrong arguments"
expect_output "$work/out" "https://github.com/acme/widget/pull/feat/a" "the PR URL is printed"
pass "opens a PR from a detached HEAD with --head, --base, and -R"

write b.txt b
j commit -m "feat(b): add b" b.txt >/dev/null 2>&1
"$jj_pr" feat/b -F "$body" >"$work/out" 2>&1
expect_output "$GH_LOG" "--head feat/b --base feat/a" "stacked PR is not based on its parent bookmark"
pass "a stacked PR is based on the pushed bookmark below it"

: >"$GH_LOG"
write a.txt a2
j squash --into feat/a a.txt >/dev/null 2>&1
"$jj_pr" feat/a >"$work/out" 2>&1
"$jj_pr" feat/b >"$work/out" 2>&1
[ "$(commit_id feat/a)" != "$(commit_id feat/b)" ] || fail "rerunning feat/a moved it up to @-"
[ "$(remote_at feat/a)" = "$(commit_id feat/a)" ] || fail "rewritten feat/a not pushed"
[ "$(remote_at feat/b)" = "$(commit_id feat/b)" ] || fail "rebased feat/b not pushed"
if grep -q '^pr edit' "$GH_LOG"; then fail "an update with nothing new called gh pr edit"; fi
expect_output "$work/out" "https://github.com/acme/widget/pull/feat/b" "update prints the PR URL"
pass "rerunning after a rewrite keeps each bookmark, pushes both, and leaves the PRs alone"

write c.txt c
j commit -m "feat(b): add c" c.txt >/dev/null 2>&1
"$jj_pr" feat/b -n >"$work/out" 2>&1
expect_output "$work/out" "bookmark in place" "an existing bookmark moved without -r"
expect_output "$work/out" "pass -r @- to include it" "the commit above the bookmark is not pointed out"
"$jj_pr" feat/b -r @- -F "$body" >"$work/out" 2>&1
expect_output "$work/out" "move bookmark from" "-r @- does not advance the bookmark"
[ "$(remote_at feat/b)" = "$(commit_id @-)" ] || fail "advanced feat/b not pushed"
expect_output "$GH_LOG" "pr edit feat/b -R acme/widget --body-file $body" "body was not refreshed"
pass "a commit on top is pointed out, and -r @- advances the bookmark and refreshes the body"

j new 'trunk()' >/dev/null 2>&1
write d.txt d
j commit -m "feat(d): add d" d.txt >/dev/null 2>&1
j bookmark create feat/d -r @- >/dev/null 2>&1
"$jj_pr" -F "$body" >"$work/out" 2>&1
[ "$(remote_at feat/d)" = "$(commit_id feat/d)" ] || fail "local-only feat/d not tracked and pushed"
expect_output "$work/out" "track on origin" "plan does not say it tracks the bookmark"
pass "NAME defaults to REV's bookmark, and a local-only bookmark is tracked before the push"

j new 'trunk()' >/dev/null 2>&1
write e.txt e
j commit -m "" e.txt >/dev/null 2>&1
expect_failure "$work/out" "$jj_pr" feat/e -F "$body"
expect_output "$work/out" "describe or resolve these commits first" "undescribed commit was not refused"
pass "an undescribed commit is refused before any push"

: >"$GH_LOG"
git --git-dir="$work/remote.git" update-ref refs/heads/main "$(commit_id feat/a)"
git --git-dir="$work/remote.git" update-ref -d refs/heads/feat/a
j git fetch >/dev/null 2>&1
"$jj_pr" -r feat/b >"$work/out" 2>&1
expect_output "$work/out" "retarget feat/a -> main" "plan does not show the retarget"
expect_output "$GH_LOG" "pr edit feat/b -R acme/widget --base main" "merged parent did not retarget the PR to trunk"
pass "after the parent merges, the stacked PR is retargeted to trunk"

expect_failure "$work/out" "$jj_pr" -r feat/b -t
expect_output "$work/out" "-t needs a value" "a missing flag value is not reported"
pass "a flag without its value is refused"

expect_failure "$work/out" "$jj_pr" -r feat/b --draft --land -F "$body"
expect_output "$work/out" "cannot land a draft PR" "draft PR with --land is not refused"
pass "--draft with --land is refused"

"$jj_pr" -r feat/b -n --land >"$work/out" 2>&1
expect_output "$work/out" "land     merge into main, fetch, and advance @" "dry run does not report land step"
pass "dry run reports land plan"

expect_failure "$work/out" "$jj_pr" feat/g -F "$body" -- g.txt
expect_output "$work/out" "paths need -m" "paths without -m are not refused"
pass "paths without -m are refused"

j new 'trunk()' >/dev/null 2>&1
write g.txt g
write h.txt h
"$jj_pr" feat/g -m "feat(g): add g" -F "$body" -- g.txt >"$work/out" 2>&1
[ "$(j diff -r feat/g --name-only)" = "g.txt" ] || fail "feat/g holds more than g.txt"
[ "$(j diff -r @ --name-only)" = "h.txt" ] || fail "h.txt did not stay in @"
pass "-m with paths commits only those paths and leaves the rest in @"

: >"$GH_LOG"
j new 'trunk()' >/dev/null 2>&1
write f.txt f
write keep.txt keep
"$jj_pr" feat/f -m "feat(f): add f" -F "$body" --land -- f.txt >"$work/out" 2>&1
expect_output "$GH_LOG" "pr create -R acme/widget --head feat/f --base main --title feat(f): add f" "pr create with -m"
expect_output "$GH_LOG" "pr view feat/f -R acme/widget --json number" "PR number not looked up"
expect_output "$GH_LOG" "/merge-async -f merge_method=merge -f merge_action=direct_merge" "async merge not called"
expect_output "$work/out" "https://github.com/acme/widget/pull/feat/f" "PR URL printed"
[ "$(commit_id 'trunk()')" = "$(commit_id @-)" ] || fail "trunk not advanced to landed commit"
[ "$(remote_at main)" = "$(commit_id @-)" ] || fail "remote main not updated"
[ "$(j diff -r @ --name-only)" = "keep.txt" ] || fail "keep.txt was left behind by --land"
pass "-m commits the paths and --land merges to trunk, fetches, and moves @ with its edits onto trunk"

: >"$GH_LOG"
j new 'trunk()' >/dev/null 2>&1
write i.txt i
j commit -m "feat(i): add i" >/dev/null 2>&1
"$jj_pr" feat/i -F "$body" --land >"$work/out" 2>&1
expect_output "$work/out" "base     main" "a merged branch left on trunk was picked as base"
[ "$(commit_id 'trunk()')" = "$(commit_id @-)" ] || fail "trunk not advanced after landing from an empty @"
[ -z "$(j diff -r @ --name-only)" ] || fail "@ is not a fresh empty change on trunk"
pass "--land from an empty @ starts a fresh change on trunk"

expect_failure "$work/out" "$jj_pr" feat/i --wait -F "$body"
expect_output "$work/out" "--wait needs --land" "--wait without --land is not refused"
pass "--wait without --land is refused"

: >"$GH_LOG"
j new 'trunk()' >/dev/null 2>&1
write k.txt k
j commit -m "feat(k): add k" >/dev/null 2>&1
main_before=$(remote_at main)
echo fail >"$GH_STATE/checks-mode"
expect_failure "$work/out" "$jj_pr" feat/k -F "$body" --land --wait
expect_output "$work/out" "checks failed" "failed checks are not reported"
expect_output "$GH_LOG" "pr checks feat/k -R acme/widget --watch --fail-fast" "checks were not watched"
if grep -qF "merge-async" "$GH_LOG"; then fail "PR merged although its checks failed"; fi
[ "$(remote_at main)" = "$main_before" ] || fail "remote main moved although checks failed"
pass "--land --wait leaves the PR open when its checks fail"

: >"$GH_LOG"
echo cancel >"$GH_STATE/checks-mode"
expect_failure "$work/out" "$jj_pr" feat/k --land --wait
expect_output "$work/out" "checks did not pass on feat/k: ci (cancel)" "a cancelled check is not reported"
if grep -qF "merge-async" "$GH_LOG"; then fail "PR merged although its check was cancelled"; fi
[ "$(remote_at main)" = "$main_before" ] || fail "remote main moved although a check was cancelled"
pass "--land --wait leaves the PR open when a check is cancelled"

"$jj_pr" feat/k -n --land --wait >"$work/out" 2>&1
expect_output "$work/out" "wait     merge only after the checks pass" "dry run does not report the wait step"
pass "dry run reports the wait plan"

: >"$GH_LOG"
echo late >"$GH_STATE/checks-mode"
"$jj_pr" feat/k --land --wait >"$work/out" 2>&1
[ "$(grep -cF -- "--json name -q length" "$GH_LOG")" -eq 2 ] || fail "did not ask again for checks that register late"
watch_line=$(grep -nF "pr checks feat/k -R acme/widget --watch" "$GH_LOG" | cut -d: -f1)
merge_line=$(grep -nF "merge-async -f" "$GH_LOG" | cut -d: -f1)
[ -n "$watch_line" ] && [ -n "$merge_line" ] && [ "$watch_line" -lt "$merge_line" ] || fail "merge did not follow the watched checks"
[ "$(remote_at main)" = "$(commit_id @-)" ] || fail "remote main not updated after checks passed"
pass "--land --wait merges after late checks pass"

: >"$GH_LOG"
j new 'trunk()' >/dev/null 2>&1
write m.txt m
j commit -m "feat(m): add m" >/dev/null 2>&1
echo pending >"$GH_STATE/merge-mode"
"$jj_pr" feat/m -F "$body" --land >"$work/out" 2>&1
expect_output "$GH_LOG" "/merge-async/u-" "a pending merge was not polled"
[ "$(remote_at main)" = "$(commit_id @-)" ] || fail "remote main not updated after the pending merge finished"
pass "--land polls a pending async merge until GitHub reports it merged"

j new 'trunk()' >/dev/null 2>&1
write n.txt n
j commit -m "feat(n): add n" >/dev/null 2>&1
echo failed >"$GH_STATE/merge-mode"
main_before=$(remote_at main)
expect_failure "$work/out" "$jj_pr" feat/n -F "$body" --land
expect_output "$work/out" "merge of feat/n ended failed: Merge conflict" "a failed merge is not reported"
[ "$(remote_at main)" = "$main_before" ] || fail "remote main moved although the merge failed"
pass "--land stops when GitHub reports the async merge failed"
