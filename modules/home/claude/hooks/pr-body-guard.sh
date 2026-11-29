#!/bin/bash
[ -n "${PR_BODY_GUARD_OFF:-}" ] && exit 0
command -v jq >/dev/null 2>&1 || exit 0
INPUT=$(cat 2>/dev/null) || exit 0
CMD=$(printf '%s' "$INPUT" | jq -r '.tool_input.command? // empty' 2>/dev/null) || exit 0
[ -n "$CMD" ] || exit 0
CWD=$(printf '%s' "$INPUT" | jq -r '.cwd? // empty' 2>/dev/null)

start='(^|[;&|(])[[:space:]]*'
if printf '%s' "$CMD" | grep -Eq "${start}(jj[[:space:]]+pr|nix[[:space:]]+run[[:space:]]+[^;&|]*jj-pr)([[:space:]]|\$)"; then
  kind=jj
  printf '%s' "$CMD" | grep -Eq '[[:space:]](-n|--dry-run|-h|--help)([[:space:]]|$)' && exit 0
elif printf '%s' "$CMD" | grep -Eq "${start}gh[[:space:]]+pr[[:space:]]+(create|edit)([[:space:]]|\$)"; then
  kind=gh
else
  exit 0
fi

deny() {
  printf 'pr-body-guard: %s Load the `pr` skill (mattpocock-skills:pr), write the body to its template (## Summary, ## Evidence, ## Merge Danger) in a file, and pass that file with -F. PR_BODY_GUARD_OFF=1 skips this check.\n' "$1" >&2
  exit 2
}

missing_in() {
  missing=
  for h in 'Summary' 'Evidence' 'Merge Danger'; do
    printf '%s\n' "$1" | grep -Eq "$2## $h" || missing="$missing \"## $h\""
  done
  [ -n "$missing" ] && deny "The PR body lacks$missing."
}

flag=$(printf '%s' "$CMD" | grep -Eo "(^|[[:space:]])(-F|--body-file)(=|[[:space:]]+)(\"[^\"]*\"|'[^']*'|[^[:space:];&|]+)" | tail -n 1)
if [ -z "$flag" ]; then
  if printf '%s' "$CMD" | grep -Eq '[[:space:]](--body|-b)(=|[[:space:]])'; then
    missing_in "$CMD" ''
    exit 0
  fi
  [ "$kind" = gh ] && [ -z "${CMD##*pr create*}" ] && deny "gh pr create has no body file."
  exit 0
fi

path=$(printf '%s' "$flag" | sed -E "s/^[[:space:]]*(-F|--body-file)(=|[[:space:]]+)//; s/^[\"']//; s/[\"']\$//")
assigns=$(printf '%s' "$CMD" | grep -Eo "(^|[;&|[:space:]])[A-Za-z_][A-Za-z0-9_]*=[^[:space:];&|]+" | sed -E 's/^[;&|[:space:]]//')
while IFS= read -r a; do
  [ -n "$a" ] || continue
  name=${a%%=*}; value=${a#*=}
  value=$(printf '%s' "$value" | sed -E "s/^[\"']//; s/[\"']\$//")
  path=${path//\$\{$name\}/$value}
  path=${path//\$$name/$value}
done <<EOF
$assigns
EOF
path=${path//\$\{HOME\}/$HOME}
path=${path//\$HOME/$HOME}
case $path in "~/"*) path="$HOME/${path#\~/}" ;; esac
case $path in *'$'*) deny "Cannot resolve the body file path \"$path\". Pass an absolute path." ;; esac
case $path in /*) ;; *) path="${CWD:-$PWD}/$path" ;; esac
[ -r "$path" ] || deny "Cannot read the body file \"$path\". Pass an absolute path to an existing file."
missing_in "$(cat "$path")" '^'
exit 0
