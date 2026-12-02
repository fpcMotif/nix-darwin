#!/bin/bash
command -v jq >/dev/null 2>&1 || exit 0
INPUT=$(cat 2>/dev/null) || exit 0
CMD=$(printf '%s' "$INPUT" | jq -r '.tool_input.command // empty' 2>/dev/null) || exit 0
[ -z "$CMD" ] && exit 0
deny() { printf '%s\n' "$1" >&2; exit 2; }

# Claude Code sends hook_event_name and applies updatedInput. Antigravity's wrapper sends neither,
# so there the same commands still deny. permissionDecision stays unset: permission rules check the rewrite.
ORIGINAL_CMD=$CMD
REWRITES=()
if [ "$(printf '%s' "$INPUT" | jq -r '.hook_event_name // empty' 2>/dev/null)" = PreToolUse ] \
   && [ -z "${TOOL_GUARD_OFF:-}" ] && [[ $CMD != *'<<'* ]]; then
  if [[ $CMD =~ ^cd[[:space:]]+[^[:space:]\;\&\|]+[[:space:]]*(\&\&|\;) ]]; then
    CMD="z${CMD#cd}"; REWRITES+=("cd DIR -> z DIR")
  fi
  sed_span='(^|[[:space:]|;&(])sed[[:space:]]+-n[[:space:]]+['"'"'"]?([0-9]+)(,([0-9]+))?p['"'"'"]?([[:space:]]|$)'
  while [[ $CMD =~ $sed_span ]]; do
    CMD=${CMD/"${BASH_REMATCH[0]}"/"${BASH_REMATCH[1]}bat -pp -r ${BASH_REMATCH[2]}:${BASH_REMATCH[4]:-${BASH_REMATCH[2]}}${BASH_REMATCH[5]}"}
    REWRITES+=("sed -n 'A,Bp' -> bat -pp -r A:B")
  done
  cp_flags='(^|[;&|][[:space:]]*)cp([[:space:]]+-[rRpa]+)*[[:space:]]+([^-[:space:]])'
  if [[ $CMD != */nix/store* ]]; then
    while [[ $CMD =~ $cp_flags ]]; do
      CMD=${CMD/"${BASH_REMATCH[0]}"/"${BASH_REMATCH[1]}fcp ${BASH_REMATCH[3]}"}
      REWRITES+=("cp [-rRpa] -> fcp")
    done
  fi
  tsc_check='(^|[;&|][[:space:]]*)((bunx|npx|pnpx|bun[[:space:]]+x)[[:space:]]+(--bun[[:space:]]+)?)?tsc(([[:space:]]+(--noEmit|-p[[:space:]]+[^-[:space:];&|][^[:space:];&|]*|--project[[:space:]]+[^-[:space:];&|][^[:space:];&|]*|--(no[A-Z]|strict|exactOptional)[A-Za-z]*))+)'
  while [[ $CMD =~ $tsc_check ]] && [[ ${BASH_REMATCH[5]} == *--noEmit* ]]; do
    tsc_args=$(printf '%s' "${BASH_REMATCH[5]//--noEmit/}" | tr -s '[:space:]' ' ')
    CMD=${CMD/"${BASH_REMATCH[0]}"/"${BASH_REMATCH[1]}bun check --no-script${tsc_args}"}
    REWRITES+=("tsc --noEmit -> bun check --no-script")
  done
  if [ "${SHELL##*/}" = zsh ]; then
    while [[ $CMD =~ \$\{PIPESTATUS\[([0-9]+)\]\} ]]; do
      CMD=${CMD/"${BASH_REMATCH[0]}"/"\${pipestatus[$((BASH_REMATCH[1] + 1))]}"}
      REWRITES+=("\${PIPESTATUS[N]} -> \${pipestatus[N+1]}")
    done
    [[ $CMD == *'${PIPESTATUS[@]}'* ]] && { CMD=${CMD//'${PIPESTATUS[@]}'/'${pipestatus[@]}'}; REWRITES+=("PIPESTATUS -> pipestatus"); }
  fi
fi

CMD_WITHOUT_HEREDOCS=$(printf '%s\n' "$CMD" | awk '
  in_heredoc { line=$0; sub(/^\t+/, "", line); if (line == term) in_heredoc=0; next }
  match($0, /<<-?[[:space:]]*["'"'"']?[A-Za-z_][A-Za-z0-9_]*/) {
    term=substr($0, RSTART, RLENGTH); sub(/<<-?[[:space:]]*["'"'"']?/, "", term); in_heredoc=1; print; next }
  { print }')

command_segments() {
  printf '%s\n' "$CMD_WITHOUT_HEREDOCS" | awk -v q="'" -v blank="${1:-}" '
    { s = s $0 "\n" }
    END {
      n = length(s); depth = 0; nest[0] = "N"; prev = "\n"
      for (i = 1; i <= n; i++) {
        c = substr(s, i, 1); pair = substr(s, i, 2)
        if (nest[depth] == "D") {
          if (c == "\\") { printf "%s", (blank ? "__" : pair); i++ }
          else if (c == "\"") { depth--; printf "%s", c }
          else if (pair == "$(") { nest[++depth] = "P"; printf "\n"; i++ }
          else if (c == "`") { nest[++depth] = "B"; printf "\n" }
          else printf "%s", (blank ? "_" : c == "\n" ? " " : c)
          continue
        }
        if (c == "\\") { printf "%s", (blank ? "\\_" : pair); i++ }
        else if (c == q || pair == "$" q) {
          j = i + (c == q ? 1 : 2)
          while (j <= n && substr(s, j, 1) != q) j += (c != q && substr(s, j, 1) == "\\") ? 2 : 1
          t = substr(s, i, j - i + 1); gsub(/\n/, " ", t); if (blank) gsub(/./, "_", t); printf "%s", t; i = j
        }
        else if (c == "\"") { nest[++depth] = "D"; printf "%s", c }
        else if (c == "#" && prev ~ /[[:space:];&|(`]/) { while (i < n && substr(s, i + 1, 1) != "\n") i++ }
        else if (pair == "&&" || pair == "||" || pair == "$(") { if (pair == "$(") nest[++depth] = "P"; printf "\n"; i++ }
        else if (c == "|" || c == ";") printf "\n"
        else if (c == "(") { nest[++depth] = "P"; printf "\n" }
        else if (c == ")" && nest[depth] == "P") { depth--; printf "%s", c }
        else if (c == "`" && nest[depth] == "B") { depth--; printf "%s", c }
        else if (c == "`") { nest[++depth] = "B"; printf "\n" }
        else printf "%s", c
        prev = c
      }
    }' \
    | sed -E 's/^[[:space:]]+//; s/^((sudo|time|nohup|exec|command|env|xargs)[[:space:]]+|[A-Za-z_][A-Za-z0-9_]*=[^[:space:]]*[[:space:]]+)*//'
}

# A str.replace whose anchor is missing edits nothing and still reports success.
# In transcripts, 33 of 44 inline python edits had no check for that.
inline_code_writes_file() {
  printf '%s' "$CMD" | grep -Eq '<<|[[:space:]]-c[[:space:]]|[[:space:]]-e[[:space:]]' \
    && printf '%s' "$CMD" | grep -Eq "open\([^)]*,[[:space:]]*(mode[[:space:]]*=[[:space:]]*)?['\"][wax]|write_text\(|writelines\(|\.write\(|writeFile"
}

# BSD sed flags differ, and the edit is unreviewable before it lands.
uses_in_place_sed() {
  printf '%s' "$CMD_WITHOUT_HEREDOCS" | grep -Eq '(^|[;&|(`[:space:]])sed[[:space:]]+(-[a-zA-Z]*i|--in-place)'
}

uses_in_place_script() {
  command_segments blank-quoted | grep -Eq '^(perl|ruby)([[:space:]]+-[^[:space:]]*)*[[:space:]]+-[0-9a-zA-Z]*i'
}

heredoc_writes_file() {
  printf '%s' "$CMD" | grep -Eq '<<' \
    && command_segments blank-quoted | grep -E '^(cat|tee)([[:space:]]|$)' | grep -E '<<' \
       | sed -E 's#[0-9]*>>?[[:space:]]*/dev/null##g' \
       | grep -Eq '(>>?[[:space:]]*[^&[:space:]>]|^tee[[:space:]]+(-a[[:space:]]+)?[^-[:space:]<])' \
    && ! command_segments | grep -E '^(cat|tee)([[:space:]]|$)' | grep -E '<<' | write_targets | writes_only_scratch
}

echo_writes_file() {
  command_segments blank-quoted | grep -Eq '(^|[&[:space:]])(echo|printf)[[:space:]][^&]*>>?[[:space:]]*([^&[:space:]>/]|/(Users|home|private|tmp|var|opt|etc)/)' \
    && ! command_segments | grep -E '(^|[&[:space:]])(echo|printf)[[:space:]]' | write_targets | writes_only_scratch
}

write_targets() {
  sed -E 's#[0-9]*>>?[[:space:]]*/dev/null##g' \
    | grep -oE '>>?[[:space:]]*[^&[:space:]>;|]+|^tee[[:space:]]+(-a[[:space:]]+)?[^-[:space:]<]+' \
    | sed -E 's/^(>>?|tee([[:space:]]+-a)?)[[:space:]]*//'
}

# Session scratchpads are throwaway, so a shell write there needs no Edit-tool review.
writes_only_scratch() {
  local target found=0
  while IFS= read -r target; do
    target=${target#[\"\']}; target=${target%[\"\']}
    if [[ $target =~ ^\$\{?([A-Za-z_][A-Za-z0-9_]*)\}?(/.*)?$ ]]; then
      local rest=${BASH_REMATCH[2]}
      [[ $CMD =~ (^|[[:space:]\;\&])${BASH_REMATCH[1]}=([^[:space:]\;\&]+) ]] || return 1
      target=${BASH_REMATCH[2]#[\"\']}; target=${target%[\"\']}$rest
    fi
    [[ $target == *..* ]] && return 1
    [[ $target =~ ^(/private)?/tmp/claude-[0-9]+/|/scratchpad(/|$) ]] || return 1
    found=1
  done
  [ "$found" = 1 ]
}

# The bypass-mode system prompt steers toward heredocs, sed -i, and inline python for file changes.
# In transcripts those errored 4-38% of the time against 0-1.5% for Edit.
if [ -z "${EDIT_GUARD_OFF:-}" ]; then
  if inline_code_writes_file; then
    deny "shell-guard: change a file with the Edit tool (exact old_string -> new_string; it fails loudly on a missed anchor, replace_all for every occurrence). Create a file with the Write tool. Inline scripts that call open(...,'w') or .write() are denied."
  fi
  if uses_in_place_sed; then
    deny "shell-guard: in-place sed is denied (16-38% error rate in your transcripts). Use the Edit tool: old_string -> new_string, replace_all: true for every occurrence."
  fi
  if uses_in_place_script; then
    deny "shell-guard: in-place perl or ruby is denied. It exits 0 when the pattern matches nothing, so a missed edit looks done. Use the Edit tool: old_string -> new_string, replace_all: true for every occurrence. A rule across files: 'sg -p PAT -r REPL --lang X DIR' then -U."
  fi
  if heredoc_writes_file; then
    deny "shell-guard: create the file with the Write tool (content lands verbatim, no heredoc quoting). Change lines with the Edit tool. A heredoc redirected into a file is denied."
  fi
  if echo_writes_file; then
    deny "shell-guard: append with the Edit tool (old_string = the current last line, new_string = that line plus the addition) or create the file with the Write tool. echo/printf into a file is denied."
  fi
fi

WORK_DIR=$(printf '%s' "$INPUT" | jq -r '.cwd // empty' 2>/dev/null); [ -z "$WORK_DIR" ] && WORK_DIR=$(pwd -P)
resolve_dir() {
  local base=$1 path=$2
  path=${path#[\"\']}; path=${path%[\"\']}
  case $path in
    '~'|'~/'*) path=$HOME${path#\~} ;;
    '$HOME'|'$HOME/'*) path=$HOME${path#\$HOME} ;;
    *'$'*|*'`'*|-) return ;;
    /*) ;;
    *) [ -n "$base" ] || return; path=$base/$path ;;
  esac
  (cd "$path" 2>/dev/null && pwd -P)
}
JJ_PR_ROUTE="shell-guard: this is a jj workspace, and PRs go through jj pr so the bookmark, push, and PR stay in step. Open or update: 'jj pr NAME -m MSG -F BODY' (write BODY with the pr skill). Land: add '--land', or '--land --wait' to gate on CI. Stack: 'jj pr' per layer, then 'gh stack link A B C'. Reading PRs (gh pr view, gh pr checks, better-github-skill scripts) stays allowed. The jj skill has the rest."
in_jj_workspace() {
  local dir=$1
  while [ -n "$dir" ] && [ "$dir" != / ]; do [ -d "$dir/.jj" ] && return 0; [ -e "$dir/.git" ] && return 1; dir=${dir%/*}; done
  return 1
}

sed_reads_stdin() {
  local words word skip=0 operands=0 explicit=0
  read -r -a words <<<"$(printf '%s' "$1" | sed -E "s/'[^']*'/Q/g; s/\"[^\"]*\"/Q/g")"
  for word in "${words[@]:1}"; do
    if [ "$skip" = 1 ]; then skip=0; continue; fi
    case $word in
      -e|-f) explicit=1; skip=1 ;;
      --expression=*|--file=*) explicit=1 ;;
      -*|*'>'*|*'<'*) ;;
      *) operands=$((operands + 1)) ;;
    esac
  done
  [ "$operands" -le $((1 - explicit)) ]
}

read_too_long() {
  local seg=$1 rest arg f n args
  rest=${CMD_WITHOUT_HEREDOCS#*"$seg"}; rest=${rest#"${rest%%[![:space:]]*}"}
  case $rest in '||'*) ;; '|'*) return 1 ;; esac
  case $seg in *'>'*|*'<'*) return 1 ;; esac
  read -r -a args <<<"$seg"
  for arg in "${args[@]:1}"; do
    case $arg in
      -r*|--line-range*) return 1 ;;
      -*) continue ;;
    esac
    f=${arg#[\"\']}; f=${f%[\"\']}
    case $f in
      '~/'*) f=$HOME/${f#\~/} ;;
      *'$'*|*'*'*|*'?'*|*'`'*) continue ;;
      /*) ;;
      *) f=$WORK_DIR/$f ;;
    esac
    [ -f "$f" ] || continue
    n=$(wc -l <"$f"); n=${n//[[:space:]]/}
    [ "$n" -gt 300 ] && { long_file=$arg; long_lines=$n; return 0; }
  done
  return 1
}

while IFS= read -r seg; do
  case "${seg%%[[:space:]]*}" in
    python|python[23]|python[23].[0-9]*|*/python|*/python[23]|*/python[23].[0-9]*|pip|pip3|pip3.[0-9]*|virtualenv|pipenv|poetry)
      [ -z "${UV_GUARD_OFF:-}" ] && deny "shell-guard: Python runs through uv. Script: 'uv run script.py' (deps in '# /// script' metadata). Stdin: uv run - <<'PY'. One-liner: uv run python -c '...'. Extra dep: 'uv run --with PKG ...'. Install: 'uv add PKG' (project) or 'uv pip install PKG'. A .venv project: 'uv run python ...' uses that .venv. A poetry project: convert it with 'uvx migrate-to-uv', then use 'uv run'. Tools: 'uvx ty check', 'ruff check --fix . && ruff format .'." ;;
  esac
  case "$seg" in
    sed|sed[[:space:]]*)
      [ -z "${TOOL_GUARD_OFF:-}" ] && ! sed_reads_stdin "$seg" && deny "shell-guard: sed on a file is denied. A span: 'bat -pp -r A:B FILE'. A file change: the Edit tool. sed in a pipe ('CMD | sed s/A/B/') is allowed." ;;
    sd|sd[[:space:]]*)
      [ -z "${TOOL_GUARD_OFF:-}" ] && deny "shell-guard: sd is not installed. A file change: the Edit tool, replace_all: true for every occurrence. A stream rewrite: 'CMD | sed s/A/B/'. A rule across files: 'sg -p PAT -r REPL --lang X DIR' then -U." ;;
    find|find[[:space:]]*)
      [ -z "${TOOL_GUARD_OFF:-}" ] && deny "shell-guard: find is denied. Use 'fd PATTERN [DIR]' (-e EXT, -t f|d, -H for hidden, -i for -iname, -d N for -maxdepth, -E GLOB for -not -path)." ;;
    awk[[:space:]]-i*)
      [ -z "${TOOL_GUARD_OFF:-}" ] && deny "shell-guard: in-place awk is denied. A file change: the Edit tool; a rule across files: 'sg -p PAT -r REPL --lang X DIR' then -U." ;;
  esac
  case "${seg%%[[:space:]]*}" in
    cd)
      [ -z "${TOOL_GUARD_OFF:-}" ] && deny "shell-guard: use 'z DIR && CMD' instead of cd. DIR is a path or a zoxide name. A tool's own directory flag also works: 'git -C DIR', 'make -C DIR', 'rg PAT DIR'." ;;
    cp)
      [ -z "${TOOL_GUARD_OFF:-}" ] && deny "shell-guard: cp is denied. Use 'fcp SRC DST' or 'fcp SRC... DIR'. fcp takes no flags: it copies directories recursively and keeps file modes, so drop -r, -R, -p, and -a. A read-only source such as /nix/store gives read-only directories, so fcp fails inside them. Copy that tree with 'tar -C SRC -cf - . | tar -C DST -xf -', then 'chmod -R u+w DST'." ;;
    cat|bat)
      [ -z "${TOOL_GUARD_OFF:-}" ] && read_too_long "$seg" \
        && deny "shell-guard: $long_file has $long_lines lines, and a whole-file read was 19% of Bash output in past sessions. Read a span: 'bat -pp -r A:B $long_file', or the Read tool with offset and limit. Find the span first with 'rg -n PAT $long_file'. A pipe ('cat FILE | head') or a file of 300 lines or fewer is allowed." ;;
  esac
  if [ -z "${TOOL_GUARD_OFF:-}" ]; then
    js_tool=$seg
    case $js_tool in
      bunx[[:space:]]*|npx[[:space:]]*|pnpx[[:space:]]*) js_tool=${js_tool#*[[:space:]]} ;;
      'bun x '*|'pnpm exec '*|'pnpm dlx '*|'yarn dlx '*) js_tool=${js_tool#*[[:space:]]}; js_tool=${js_tool#*[[:space:]]} ;;
    esac
    js_tool=${js_tool#"${js_tool%%[![:space:]]*}"}; js_tool=${js_tool#--bun }
    case "${js_tool%%[[:space:]]*}" in
      tsc|*/tsc|vue-tsc|*/vue-tsc)
        deny "shell-guard: tsc is denied. Type-check with 'bun check -b'. It follows tsconfig references like 'tsc -b' and reports the same errors. One project: 'bun check -p DIR'. A file and its imports: 'bun check FILE'. A repo with a typecheck script: 'bun run typecheck'." ;;
      eslint|*/eslint|oxlint|*/oxlint)
        deny "shell-guard: eslint and oxlint are denied. Lint with 'bun lint --type-aware', and add --fix to apply fixes. A repo with a lint script: 'bun run lint'." ;;
      prettier|*/prettier|oxfmt|*/oxfmt)
        deny "shell-guard: prettier and oxfmt are denied. Format with 'bun fmt', or check with 'bun fmt --check'. A repo with a format script: 'bun run format' or 'bun run format:check'." ;;
    esac
  fi
  [ -n "${JJ_GUARD_OFF:-}" ] && continue
  read -r -a words <<<"$seg"
  case "${words[0]}" in
    cd) WORK_DIR=$(resolve_dir "$WORK_DIR" "${words[1]:-$HOME}") ;;
    z)
      # Mirrors the z function in shell/zoxide.nix.
      case "${#words[@]}:${words[1]:-}" in
        1:) WORK_DIR=$HOME ;;
        2:-) WORK_DIR= ;;
        2:*) z_dir=$(resolve_dir "$WORK_DIR" "${words[1]}")
             [ -n "$z_dir" ] || z_dir=$(zoxide query --exclude "$WORK_DIR" -- "${words[1]}" 2>/dev/null)
             WORK_DIR=$z_dir ;;
        *) WORK_DIR=$(zoxide query --exclude "$WORK_DIR" -- "${words[@]:1}" 2>/dev/null) ;;
      esac ;;
    git)
      git_dir=$WORK_DIR; i=1
      while [ "$i" -lt "${#words[@]}" ]; do
        case "${words[$i]}" in
          -C) git_dir=$(resolve_dir "$git_dir" "${words[$((i + 1))]}"); i=$((i + 2)) ;;
          -c|--git-dir|--work-tree|--namespace) i=$((i + 2)) ;;
          -*) i=$((i + 1)) ;;
          *) break ;;
        esac
      done
      case "${words[$i]:-}" in
        add|commit|checkout|switch|stash|reset|restore|rebase|merge|cherry-pick|revert|pull|am|rm|mv)
          in_jj_workspace "$git_dir" && deny "shell-guard: '$git_dir' is a jj workspace, and 'git ${words[$i]}' desyncs jj's working copy. Use jj: add -> nothing (jj tracks every file); commit -> 'jj commit -m MSG'; checkout/switch -> 'jj new REV' or 'jj edit REV'; stash -> 'jj new @-'; reset/restore -> 'jj restore'; rebase -> 'jj rebase'; merge -> 'jj new A B'; pull -> 'jj git fetch'. Read-only git (log, show, diff, blame) stays allowed. The jj skill has the rest." ;;
        worktree)
          [ "${words[$((i + 1))]:-}" = add ] && in_jj_workspace "$git_dir" && deny "shell-guard: '$git_dir' is a jj workspace, and a Git worktree is a checkout jj does not track. Run 'jj workspace add --name NAME -r REV ../REPO.NAME'. Bring a checkout's commits back under @ with 'agent-checkout land NAME'." ;;
        push)
          in_jj_workspace "$git_dir" && deny "$JJ_PR_ROUTE" ;;
      esac ;;
    gh)
      i=1
      while [ "$i" -lt "${#words[@]}" ]; do
        case "${words[$i]}" in
          -R|--repo) i=$((i + 2)) ;;
          -*) i=$((i + 1)) ;;
          *) break ;;
        esac
      done
      gh_cmd="${words[$i]:-} ${words[$((i + 1))]:-}"
      case $gh_cmd in
        'pr create'|'pr merge'|'stack init'|'stack add'|'stack submit'|'stack rebase'|'stack sync'|'stack push')
          in_jj_workspace "$WORK_DIR" && deny "$JJ_PR_ROUTE" ;;
        'pr edit')
          case " ${words[*]} " in
            *' --body '*|*' --body-file '*|*' -b '*|*' -F '*|*' --title '*|*' -t '*|*' --base '*|*' -B '*)
              in_jj_workspace "$WORK_DIR" && deny "$JJ_PR_ROUTE" ;;
          esac ;;
      esac ;;
  esac
done <<EOF
$(command_segments)
EOF

# The Bash tool runs $SHELL. zsh spells it pipestatus and counts from 1, so ${PIPESTATUS[0]} expands
# to nothing and a failed build reads as an empty status.
if [ -z "${TOOL_GUARD_OFF:-}" ] && [ "${SHELL##*/}" = zsh ] \
   && printf '%s' "$CMD_WITHOUT_HEREDOCS" | sed -E "s/'[^']*'//g" | grep -Eq '\$\{?PIPESTATUS'; then
  deny "shell-guard: the Bash tool runs zsh, where PIPESTATUS is unset. Use \${pipestatus[1]} for the first command's status (zsh counts from 1), or drop the pipe and read \$?."
fi
if [ "$CMD" != "$ORIGINAL_CMD" ]; then
  printf '%s' "$INPUT" | jq -c --arg c "$CMD" --arg why "$(IFS=';'; printf '%s' "${REWRITES[*]}")" '{hookSpecificOutput: {
    hookEventName: "PreToolUse",
    updatedInput: (.tool_input + {command: $c}),
    additionalContext: "shell-guard rewrote this command (\($why | split(";") | unique | join(", "))) and ran: \($c)"}}'
fi
exit 0
