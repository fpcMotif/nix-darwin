#!/usr/bin/env bash
set -euo pipefail

root=$1

recipes=$(grep -oE '^@?[a-z][a-z0-9-]*' "$root/justfile" | tr -d @ | sort -u)

docs=$(
  cd "$root"
  find docs modules/home/agent-instructions modules/home/claude -type f -name '*.md'
  printf '%s\n' AGENTS.md GLOSSARY.md PANIC.md tests/README.md
)

fail=0
while IFS= read -r doc; do
  [ -f "$root/$doc" ] || continue
  while IFS=: read -r line name; do
    if ! printf '%s\n' "$recipes" | grep -qxF "$name"; then
      echo "$doc:$line names \`just $name\`, which the justfile does not define" >&2
      fail=1
    fi
  done < <(grep -noE '`just [a-z][a-z0-9-]*' "$root/$doc" | sed 's/`just //')
  while IFS=: read -r line path; do
    if [ ! -e "$root/$path" ]; then
      echo "$doc:$line names $path, which does not exist" >&2
      fail=1
    fi
  done < <(grep -noE '(^|[^A-Za-z0-9_./-])scripts/[A-Za-z0-9_.-]+\.(sh|py)' "$root/$doc" | sed -E 's/:[^:]*(scripts\/)/:\1/')
done <<<"$docs"

exit "$fail"
