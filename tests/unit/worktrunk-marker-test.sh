#!/usr/bin/env bash
set -euo pipefail
unset CDPATH

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
TMP=$(cd -- "$TMP" >/dev/null && pwd -P)

if [ -n "${1:-}" ]; then
  BIN=$1
else
  SCRIPT_DIR=$(cd -- "$(dirname "$0")" >/dev/null && pwd -P)
  BIN="$TMP/worktrunk-marker"
  "${CC:-cc}" -O2 -Wall -Wextra -Werror -std=c11 -o "$BIN" "$SCRIPT_DIR/../../pkgs/claude-hooks/worktrunk-marker.c"
fi

STUB="$TMP/wt-stub"
LOG="$TMP/wt.log"
STDIN_LOG="$TMP/wt-stdin.log"
cat > "$STUB" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
{
  printf 'ARGC=%s' "$#"
  for arg in "$@"; do
    printf '|%s' "$arg"
  done
  printf '\n'
} >> "$WT_LOG"
cat > "$WT_STDIN_LOG"
printf 'noisy stdout\n'
printf 'noisy stderr\n' >&2
exit "${WT_EXIT_CODE:-0}"
EOF
chmod +x "$STUB"

export WT_BIN_OVERRIDE="$STUB"
export WT_LOG="$LOG"
export WT_STDIN_LOG="$STDIN_LOG"

pass=0
fail=0

assert_case() {
  local name=$1 dir=$2 rc_want=$3 log_want=$4
  shift 4
  rm -f "$LOG" "$STDIN_LOG"
  local stdout_file="$TMP/out" stderr_file="$TMP/err"
  local rc=0
  (cd -- "$dir" >/dev/null && printf 'leaked-stdin\n' | "$BIN" "$@" >"$stdout_file" 2>"$stderr_file") || rc=$?
  local got_out got_err got_log got_stdin
  got_out=$(cat "$stdout_file")
  got_err=$(cat "$stderr_file")
  got_log=""
  if [ -f "$LOG" ]; then
    got_log=$(cat "$LOG")
  fi
  got_stdin=""
  if [ -f "$STDIN_LOG" ]; then
    got_stdin=$(cat "$STDIN_LOG")
  fi
  if [ "$rc" -ne "$rc_want" ] || [ -n "$got_out" ] || [ -n "$got_err" ] || [ "$got_log" != "$log_want" ] || [ -n "$got_stdin" ]; then
    fail=$((fail + 1))
    printf 'FAIL: %s\n  rc: want=%s got=%s\n  out=%q err=%q stdin=%q\n  log want=%q\n  log got =%q\n' \
      "$name" "$rc_want" "$rc" "$got_out" "$got_err" "$got_stdin" "$log_want" "$got_log" >&2
  else
    pass=$((pass + 1))
  fi
}

NONGIT="$TMP/nongit/deep"
mkdir -p "$NONGIT"
assert_case "non-git working" "$NONGIT" 0 "" working
assert_case "non-git waiting" "$NONGIT" 0 "" waiting
assert_case "non-git clear" "$NONGIT" 0 "" clear

DETACHED="$TMP/detached"
mkdir -p "$DETACHED/.git" "$DETACHED/sub/nested"
printf '34397028b87ad08e150b2c33030aeb0aa18372cf\n' > "$DETACHED/.git/HEAD"
assert_case "detached HEAD root" "$DETACHED" 0 "" working
assert_case "detached HEAD subdir" "$DETACHED/sub/nested" 0 "" working

TAG_HEAD="$TMP/tag-head"
mkdir -p "$TAG_HEAD/.git"
printf 'ref: refs/tags/v1.0.0\n' > "$TAG_HEAD/.git/HEAD"
assert_case "tag ref HEAD skipped" "$TAG_HEAD" 0 "" working

BRANCH="$TMP/branch"
mkdir -p "$BRANCH/.git" "$BRANCH/sub/deep"
printf 'ref: refs/heads/main\n' > "$BRANCH/.git/HEAD"
assert_case "branch working" "$BRANCH" 0 "ARGC=5|config|state|marker|set|🤖" working
assert_case "branch waiting" "$BRANCH" 0 "ARGC=5|config|state|marker|set|💬" waiting
assert_case "branch clear" "$BRANCH" 0 "ARGC=4|config|state|marker|clear" clear
assert_case "branch subdir working" "$BRANCH/sub/deep" 0 "ARGC=5|config|state|marker|set|🤖" working

assert_case "invalid arg bogus" "$BRANCH" 0 "" bogus
assert_case "missing arg" "$BRANCH" 0 ""

WT_EXIT_CODE=1 assert_case "wt exit 1 ignored" "$BRANCH" 0 "ARGC=5|config|state|marker|set|🤖" working

MAIN_GIT="$TMP/main-git"
mkdir -p "$MAIN_GIT/worktrees/feat-abs" "$MAIN_GIT/worktrees/feat-rel" "$MAIN_GIT/worktrees/detached-wt"
printf 'ref: refs/heads/feat\n' > "$MAIN_GIT/worktrees/feat-abs/HEAD"
printf 'ref: refs/heads/rel-feat\n' > "$MAIN_GIT/worktrees/feat-rel/HEAD"
printf 'deadbeefdeadbeefdeadbeefdeadbeefdeadbeef\n' > "$MAIN_GIT/worktrees/detached-wt/HEAD"

WT_ABS="$TMP/wt-abs"
mkdir -p "$WT_ABS/sub"
printf 'gitdir: %s/worktrees/feat-abs\n' "$MAIN_GIT" > "$WT_ABS/.git"
assert_case "worktree absolute gitdir" "$WT_ABS" 0 "ARGC=5|config|state|marker|set|🤖" working
assert_case "worktree absolute gitdir subdir" "$WT_ABS/sub" 0 "ARGC=5|config|state|marker|set|💬" waiting

WT_REL="$TMP/wt-rel"
mkdir -p "$WT_REL/sub/dir"
printf 'gitdir:\t ../main-git/worktrees/feat-rel  \r\n' > "$WT_REL/.git"
assert_case "worktree relative gitdir" "$WT_REL" 0 "ARGC=5|config|state|marker|set|🤖" working
assert_case "worktree relative gitdir subdir" "$WT_REL/sub/dir" 0 "ARGC=4|config|state|marker|clear" clear

WT_DETACHED="$TMP/wt-detached"
mkdir -p "$WT_DETACHED"
printf 'gitdir: ../main-git/worktrees/detached-wt\n' > "$WT_DETACHED/.git"
assert_case "worktree detached HEAD" "$WT_DETACHED" 0 "" working

NESTED_JJ="$BRANCH/inner-jj"
mkdir -p "$NESTED_JJ/.git"
printf '7bf67a67959ca6520b794c3b715923488bbf6124\n' > "$NESTED_JJ/.git/HEAD"
assert_case "does not walk past detached repo root" "$NESTED_JJ" 0 "" working

NESTED_BAD_FILE="$BRANCH/inner-bad"
mkdir -p "$NESTED_BAD_FILE"
printf 'garbage\n' > "$NESTED_BAD_FILE/.git"
assert_case "does not walk past malformed .git file" "$NESTED_BAD_FILE" 0 "" working

WT_BIN_OVERRIDE="$TMP/no-such-wt" assert_case "missing wt binary exits 0" "$BRANCH" 0 "" working

printf 'worktrunk-marker-test: %d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]
