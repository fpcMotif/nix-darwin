#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  echo "usage: gh-repo-facts-test.sh GH-REPO-FACTS" >&2
  exit 2
fi
tool=$1

work=$(mktemp -d "${TMPDIR:-/tmp}/gh-repo-facts.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
export HOME=$work
export GH_REPO_FACTS_DELAY=0
export STUB=$work/stub
mkdir -p "$work/bin"

{
  printf '#!%s\n' "$BASH"
  cat <<'EOF'
name='' ref='' sha='' post=0
for arg in "$@"; do
  case $arg in
    name=*) name=${arg#name=} ;;
    ref=*) ref=${arg#ref=} ;;
    sha=*) sha=${arg#sha=} ;;
    POST) post=1 ;;
  esac
done
timeout() { echo 'Post "https://api.github.com": net/http: TLS handshake timeout' >&2; exit 1; }
take() {
  local n
  n=$(cat "$STUB/$1" 2>/dev/null || echo 0)
  [ "$n" -gt 0 ] || return 1
  echo "$((n - 1))" >"$STUB/$1"
}
if [ "$post" = 1 ]; then
  echo post >>"$STUB/posts"
  if [ -f "$STUB/denied" ]; then echo 'gh: Resource not accessible (HTTP 403)' >&2; exit 1; fi
  if take lost-replies; then echo "$sha" >"$STUB/branch"; timeout; fi
  if take post-timeouts; then timeout; fi
  echo "$sha" >"$STUB/branch"
  echo '{}'
  exit 0
fi
echo "$name" >>"$STUB/reads"
if take read-timeouts; then timeout; fi
case $name in
  gone)
    echo '{"data":{"repository":null},"errors":[{"type":"NOT_FOUND","message":"Could not resolve"}]}'
    echo 'gh: Could not resolve' >&2
    exit 1
    ;;
  badauth)
    echo '{"message":"Bad credentials","status":"401"}'
    echo 'gh: Bad credentials (HTTP 401)' >&2
    exit 1
    ;;
esac
if [ -n "$ref" ]; then
  target=null
  [ ! -f "$STUB/branch" ] || target="{\"target\":{\"oid\":\"$(cat "$STUB/branch")\"}}"
  head='{"target":{"oid":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}}'
  [ "$name" != empty ] || head=null
  printf '{"data":{"repository":{"defaultBranchRef":%s,"ref":%s}}}\n' "$head" "$target"
  exit 0
fi
issues=true workflows='{"entries":[{"name":"ci.yml"}]}'
[ "$name" != bare ] || { issues=false; workflows=null; }
printf '{"data":{"repository":{"nameWithOwner":"acme/%s","isFork":false,"visibility":"PUBLIC","hasIssuesEnabled":%s,"viewerPermission":"ADMIN","parent":null,"defaultBranchRef":{"name":"main"},"licenseInfo":null,"refs":{"totalCount":1,"nodes":[{"name":"main"}]},"labels":{"totalCount":0,"nodes":[]},"issues":{"totalCount":1,"nodes":[{"number":7,"state":"OPEN","title":"Seven"}]},"object":%s}}}\n' "$name" "$issues" "$workflows"
EOF
} >"$work/bin/gh"
chmod +x "$work/bin/gh"
export PATH=$work/bin:$PATH

reset() { rm -rf "$STUB"; mkdir -p "$STUB"; : >"$STUB/posts"; : >"$STUB/reads"; }
fail() { echo "FAIL $1" >&2; cat "$work/out" "$work/err" >&2; exit 1; }
run() {
  local want=$1 got=0
  shift
  "$tool" "$@" >"$work/out" 2>"$work/err" || got=$?
  [ "$got" = "$want" ] || fail "exit $got, wanted $want: $*"
}
has() { jq -se "$1" "$work/out" >/dev/null || fail "output does not match: $1"; }
count() { [ "$(wc -l <"$STUB/$1" | tr -d ' ')" = "$2" ] || fail "$1: wanted $2 calls"; }

a=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa
b=bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb

reset
run 0 acme/full acme/gone acme/bare
has 'map(.state) == ["ok", "missing", "ok"]'
has '.[0].workflows == ["ci.yml"] and .[0].issues == ["#7 OPEN Seven"]'
has '.[2].workflows == "none" and .[2].issues == "disabled"'
count reads 3
[ ! -s "$work/err" ] || fail "normal results wrote to stderr"

reset
echo 2 >"$STUB/read-timeouts"
run 0 acme/full
count reads 3

reset
echo 9 >"$STUB/read-timeouts"
run 1 acme/full
count reads 3

reset
run 1 acme/full acme/badauth
has 'length == 1 and .[0].repo == "acme/full"'
count reads 2

reset
run 0 create-branch acme/full blood
has '.[0].state == "created" and .[0].sha == "'"$a"'"'
run 0 create-branch acme/full blood
has '.[0].state == "exists"'
run 1 create-branch acme/full blood "$b"
count posts 1

reset
echo 2 >"$STUB/post-timeouts"
run 0 create-branch acme/full blood "$b"
has '.[0].state == "created" and .[0].sha == "'"$b"'"'
count posts 3

reset
echo 1 >"$STUB/lost-replies"
run 0 create-branch acme/full blood
has '.[0].state == "created"'
count posts 1

reset
echo 2 >"$STUB/post-timeouts"
echo 0 >"$STUB/lost-replies"
touch "$STUB/denied"
run 1 create-branch acme/full blood
count posts 1

reset
echo 9 >"$STUB/post-timeouts"
run 1 create-branch acme/full blood
count posts 3

reset
run 1 create-branch acme/gone blood
run 1 create-branch acme/empty blood
count posts 0
run 2
run 2 not-a-repo
run 2 create-branch acme/full
run 2 create-branch acme/full blood abc123
run 0 --help

echo "PASS gh-repo-facts"
