#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat >&2 <<'EOF'
agent-checkout: parallel checkouts for agents, as JJ workspaces in .jj repositories

  agent-checkout create                         WorktreeCreate hook: reads {name, cwd} on stdin, prints the new path
  agent-checkout create-many [--cwd DIR] N...   Create multiple workspaces, prints NAME<TAB>PATH per line
  agent-checkout remove                         WorktreeRemove hook: reads {worktree_path} on stdin
  agent-checkout remove-many PATH1 [PATH2 ...]  Remove multiple clean checkouts
  agent-checkout land TARGET1 [TARGET2 ...]     Move commits from checkouts under @ in this JJ repository, then remove them.
                                                Each TARGET is a JJ workspace name, a Git branch, or a checkout path.
  agent-checkout status [--json] [--cwd DIR]    Show non-default workspaces with path, existence, unlanded commits, and changed files
EOF
  exit 2
}

die() { printf 'agent-checkout: %s\n' "$1" >&2; exit 1; }

# A base commit copies the parent's @ instead of sitting on top of it.
# A workspace whose @ descends from the parent's @ goes stale on every parent edit.
base_revset() { printf 'description(exact:"agent-base: %s\\n") & mutable()' "$1"; }

valid_name() {
  [[ $1 =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]] || die "invalid worktree name '$1'"
}

read_ignored_config() {
  local src=$1
  local settings=${CLAUDE_SETTINGS:-$HOME/.claude/settings.json}
  local dir file
  SYMLINK_DIRS=()
  INCLUDE_FILES=()
  BASE_AUTO_TRACK=""
  BASE_AUTO_TRACK_READ=0
  if [ -f "$settings" ]; then
    while IFS= read -r dir; do
      if [ -n "$dir" ] && [ -e "$src/$dir" ]; then
        SYMLINK_DIRS+=("$dir")
      fi
    done < <(jq -r '.worktree.symlinkDirectories // [] | .[]' "$settings")
  fi
  if [ -f "$src/.worktreeinclude" ] && git -C "$src" rev-parse --git-dir >/dev/null 2>&1; then
    while IFS= read -r file; do
      if [ -n "$file" ]; then
        INCLUDE_FILES+=("$file")
      fi
    done < <(git -C "$src" ls-files --others --ignored --exclude-from=.worktreeinclude)
  fi
}

apply_ignored_files() {
  local src=$1 dst=$2 is_jj=${3:-0} dir file track parent
  local -a linked=()
  for dir in ${SYMLINK_DIRS[@]+"${SYMLINK_DIRS[@]}"}; do
    [ ! -e "$dst/$dir" ] || continue
    parent=$dst/$dir
    parent=${parent%/*}
    [ -d "$parent" ] || mkdir -p "$parent"
    ln -s "$src/$dir" "$dst/$dir"
    linked+=("$dir")
  done
  # A `node_modules/` ignore rule matches directories only, so jj would commit the symlink.
  if [ "${#linked[@]}" -gt 0 ] && [ "$is_jj" = 1 ]; then
    if [ "$BASE_AUTO_TRACK_READ" -eq 0 ]; then
      BASE_AUTO_TRACK=$(jj -R "$dst" --ignore-working-copy config get snapshot.auto-track 2>/dev/null || printf 'all()')
      BASE_AUTO_TRACK_READ=1
    fi
    track=$BASE_AUTO_TRACK
    for dir in "${linked[@]}"; do track="$track ~ root:\"$dir\""; done
    jj -R "$dst" --ignore-working-copy config set --workspace snapshot.auto-track "'$track'"
  fi
  for file in ${INCLUDE_FILES[@]+"${INCLUDE_FILES[@]}"}; do
    [ -e "$dst/$file" ] && continue
    if [[ $file == */* ]]; then
      parent=$dst/${file%/*}
      [ -d "$parent" ] || mkdir -p "$parent"
    fi
    cp -pR "$src/$file" "$dst/$file"
  done
}

link_ignored_files() {
  local src=$1 dst=$2 is_jj=${3:-0}
  read_ignored_config "$src"
  apply_ignored_files "$src" "$dst" "$is_jj"
}

jj_at_is_clean() {
  [ "$(jj -R "$1" log --no-graph -r '@' -T 'empty && parents.len() == 1' 2>/dev/null)" = true ]
}

create_jj_workspace() {
  local root=$1 name=$2 path=$3 clean=$4 sparse_empty=${5:-0} base
  local -a extra=()
  if [ "$sparse_empty" = 1 ]; then
    extra=(--sparse-patterns empty)
  fi
  if [ "$clean" = 1 ]; then
    jj -R "$root" workspace add ${extra[@]+"${extra[@]}"} --name "$name" -r @- "$path" >&2
  else
    base=$(base_revset "$name")
    jj -R "$root" --ignore-working-copy new --no-edit -m "agent-base: $name" @- >&2
    jj -R "$root" --ignore-working-copy restore --from @ --into "$base" >&2
    jj -R "$root" workspace add ${extra[@]+"${extra[@]}"} --name "$name" -r "$base" "$path" >&2
  fi
}

create_git_worktree() {
  local root=$1 name=$2 path
  if command -v wt >/dev/null 2>&1; then
    path=$( (cd "$root" && wt switch --create "$name" --base HEAD --no-cd --format json) | jq -r '.path')
  else
    path=$(dirname "$root")/$(basename "$root").$name
    git -C "$root" worktree add -b "$name" "$path" HEAD >&2
  fi
  printf '%s\n' "$path"
}

create() {
  local input name cwd root path is_jj=0 clean=0
  input=$(cat)
  { IFS= read -r -d '' name && IFS= read -r -d '' cwd; } < <(jq -j '(.name // ""), "\u0000", (.cwd // ""), "\u0000"' <<<"$input") || die "invalid JSON input"
  valid_name "$name"
  [ -d "$cwd" ] || die "cwd '$cwd' is not a directory"

  if root=$(jj -R "$cwd" root 2>/dev/null); then
    is_jj=1
    path=$(dirname "$root")/$(basename "$root").$name
    [ -e "$path" ] && die "$path already exists"
    if jj_at_is_clean "$root"; then clean=1; fi
    create_jj_workspace "$root" "$name" "$path" "$clean"
  elif root=$(git -C "$cwd" rev-parse --show-toplevel 2>/dev/null); then
    path=$(create_git_worktree "$root" "$name")
  else
    die "'$cwd' is not inside a JJ or Git repository"
  fi
  [ -d "$path" ] || die "checkout '$path' was not created"
  link_ignored_files "$root" "$path" "$is_jj"
  printf '%s\n' "$path"
}

create_many() {
  local cwd=$PWD root clean=0 name path seen="" i pid rc=0 need_apply=0 sparse_empty=0
  local -a names=() paths=() pids=()
  while [ "$#" -gt 0 ]; do
    case "$1" in
      --cwd)
        [ "$#" -ge 2 ] || usage
        cwd=$2
        shift 2
        ;;
      --cwd=*)
        cwd=${1#--cwd=}
        shift
        ;;
      --)
        shift
        while [ "$#" -gt 0 ]; do names+=("$1"); shift; done
        ;;
      -*)
        usage
        ;;
      *)
        names+=("$1")
        shift
        ;;
    esac
  done
  [ "${#names[@]}" -gt 0 ] || usage
  [ -d "$cwd" ] || die "cwd '$cwd' is not a directory"

  for name in "${names[@]}"; do
    valid_name "$name"
    case " $seen " in
      *" $name "*) die "duplicate worktree name '$name'" ;;
    esac
    seen="$seen $name"
  done

  if root=$(jj -R "$cwd" root 2>/dev/null); then
    for name in "${names[@]}"; do
      path=$(dirname "$root")/$(basename "$root").$name
      [ -e "$path" ] && die "$path already exists"
      paths+=("$path")
    done
    if jj_at_is_clean "$root"; then clean=1; fi
    if [ "${#names[@]}" -gt 1 ] && [ "$(jj -R "$root" --ignore-working-copy sparse list 2>/dev/null || true)" = "." ]; then
      sparse_empty=1
    fi
    read_ignored_config "$root"
    if [ "${#SYMLINK_DIRS[@]}" -gt 0 ]; then
      BASE_AUTO_TRACK=$(jj -R "$root" --ignore-working-copy config get snapshot.auto-track 2>/dev/null || printf 'all()')
      BASE_AUTO_TRACK_READ=1
      need_apply=1
    elif [ "${#INCLUDE_FILES[@]}" -gt 0 ]; then
      need_apply=1
    fi
    for i in "${!names[@]}"; do
      name=${names[$i]}
      path=${paths[$i]}
      create_jj_workspace "$root" "$name" "$path" "$clean" "$sparse_empty"
      [ -d "$path" ] || die "checkout '$path' was not created"
      if [ "$sparse_empty" -eq 1 ] || [ "$need_apply" -eq 1 ]; then
        (
          if [ "$sparse_empty" -eq 1 ]; then
            jj -R "$path" sparse reset >&2
          fi
          if [ "$need_apply" -eq 1 ]; then
            apply_ignored_files "$root" "$path" 1
          fi
        ) &
        pids+=($!)
      fi
    done
    for pid in ${pids[@]+"${pids[@]}"}; do
      wait "$pid" || rc=1
    done
    [ "$rc" -eq 0 ] || die "failed to initialize workspace"
    for i in "${!names[@]}"; do
      printf '%s\t%s\n' "${names[$i]}" "${paths[$i]}"
    done
  elif root=$(git -C "$cwd" rev-parse --show-toplevel 2>/dev/null); then
    read_ignored_config "$root"
    if [ "${#SYMLINK_DIRS[@]}" -gt 0 ] || [ "${#INCLUDE_FILES[@]}" -gt 0 ]; then
      need_apply=1
    fi
    for name in "${names[@]}"; do
      path=$(create_git_worktree "$root" "$name")
      [ -d "$path" ] || die "checkout '$path' was not created"
      paths+=("$path")
      if [ "$need_apply" -eq 1 ]; then
        apply_ignored_files "$root" "$path" 0 &
        pids+=($!)
      fi
    done
    for pid in ${pids[@]+"${pids[@]}"}; do
      wait "$pid" || rc=1
    done
    [ "$rc" -eq 0 ] || die "failed to initialize ignored files in worktree"
    for i in "${!names[@]}"; do
      printf '%s\t%s\n' "${names[$i]}" "${paths[$i]}"
    done
  else
    die "'$cwd' is not inside a JJ or Git repository"
  fi
}

workspace_name_at() {
  local path=$1 name root norm
  [ -d "$path" ] || return 1
  name=$(jj -R "$path" workspace list -T 'if(target.current_working_copy(), name ++ "\n", "")' 2>/dev/null) || return 1
  [ -n "$name" ] && [[ $name != *$'\n'* ]] || return 1
  root=$(jj -R "$path" workspace root --name "$name" 2>/dev/null) || return 1
  norm=$(cd "$path" 2>/dev/null && pwd -P) || return 1
  [ "$root" = "$path" ] || [ "$root" = "$norm" ] || return 1
  printf '%s\n' "$name"
}

list_base_names() {
  local repo=$1 ignore_wc=${2:-0}
  local -a extra=()
  if [ "$ignore_wc" = 1 ]; then extra=(--ignore-working-copy); fi
  jj -R "$repo" ${extra[@]+"${extra[@]}"} log --no-graph -r 'description(substring:"agent-base: ") & mutable()' -T 'if(description.lines().len() == 1, description.first_line() ++ "\n", "")' 2>/dev/null || true
}

base_exists() {
  local repo=$1 name=$2
  [ -n "$(jj -R "$repo" log --no-graph -r "$(base_revset "$name")" -T '"x"' 2>/dev/null)" ]
}

# Commits the agent made in workspace NAME, excluding the copied base and empty commits.
workspace_work() {
  local repo=$1 name=$2 against=${3:-@} has_base=${4:-} base
  if [ -z "$has_base" ]; then
    if base_exists "$repo" "$name"; then has_base=1; else has_base=0; fi
  fi
  if [ "$has_base" = 1 ]; then
    base=$(base_revset "$name")
    printf '(%s)::"%s"@ ~ (%s) ~ empty()' "$base" "$name" "$base"
  else
    printf '(::"%s"@ ~ ::(%s)) ~ empty()' "$name" "$against"
  fi
}

forget_workspace() {
  local repo=$1 name=$2 path=$3 has_base=${4:-} base
  if [ -z "$has_base" ]; then
    if base_exists "$repo" "$name"; then has_base=1; else has_base=0; fi
  fi
  jj -R "$repo" workspace forget "$name" >&2
  if [ "$has_base" = 1 ]; then
    base=$(base_revset "$name")
    jj -R "$repo" abandon "($base)::" >&2
  fi
  rm -rf -- "$path"
}

remove() {
  local path name count repo branch has_base=0 revs
  path=$(jq -r '.worktree_path // empty')
  [ -d "$path" ] || exit 0
  if name=$(workspace_name_at "$path"); then
    jj -R "$path" status >/dev/null
    repo=$(jj -R "$path" workspace root --name default 2>/dev/null || printf '%s' "$path")
    if base_exists "$repo" "$name"; then has_base=1; fi
    revs=$(workspace_work "$repo" "$name" "working_copies() ~ \"$name\"@" "$has_base")
    count=$(jj -R "$repo" log --no-graph -r "$revs" -T '"x\n"' | wc -l)
    [ "$count" -eq 0 ] || die "workspace '$name' holds $count unlanded commits; run 'agent-checkout land $name' in the main workspace"
    forget_workspace "$repo" "$name" "$path" "$has_base"
  else
    repo=$(dirname "$(git -C "$path" rev-parse --path-format=absolute --git-common-dir)")
    branch=$(git -C "$path" branch --show-current)
    git -C "$repo" worktree remove "$path" >&2
    if [ -n "$branch" ] && ! git -C "$repo" branch -d "$branch" >&2; then
      printf 'agent-checkout: kept branch %s, which has unmerged commits\n' "$branch" >&2
    fi
  fi
}

remove_many() {
  [ "$#" -gt 0 ] || usage
  local path name repo="" jj_repo="" branch base_lines all_revs="" revs count has_base i
  local -a jj_names=() jj_paths=() jj_revs=() abandon_revs=()
  local -a git_paths=() git_repos=() git_branches=()
  local -a rm_paths=() pids=()
  local seen_jj="" seen_git=""

  for path in "$@"; do
    [ -d "$path" ] || continue
    if name=$(workspace_name_at "$path"); then
      case " $seen_jj " in
        *" $name "*) continue ;;
      esac
      seen_jj="$seen_jj $name"
      jj -R "$path" status >/dev/null
      if [ -z "$jj_repo" ]; then
        jj_repo=$(jj -R "$path" workspace root --name default 2>/dev/null || printf '%s' "$path")
      fi
      jj_names+=("$name")
      jj_paths+=("$path")
    else
      path=$(cd "$path" && pwd -P)
      case " $seen_git " in
        *" $path "*) continue ;;
      esac
      seen_git="$seen_git $path"
      repo=$(dirname "$(git -C "$path" rev-parse --path-format=absolute --git-common-dir)")
      branch=$(git -C "$path" branch --show-current)
      git_paths+=("$path")
      git_repos+=("$repo")
      git_branches+=("$branch")
    fi
  done

  if [ "${#jj_names[@]}" -gt 0 ]; then
    base_lines=$(list_base_names "$jj_repo")
    for i in "${!jj_names[@]}"; do
      name=${jj_names[$i]}
      has_base=0
      if [ -n "$base_lines" ] && printf '%s\n' "$base_lines" | grep -qxF "agent-base: $name"; then
        if base_exists "$jj_repo" "$name"; then
          has_base=1
          abandon_revs+=("($(base_revset "$name"))::")
        fi
      fi
      revs=$(workspace_work "$jj_repo" "$name" "working_copies() ~ \"$name\"@" "$has_base")
      jj_revs+=("$revs")
      if [ -z "$all_revs" ]; then
        all_revs="($revs)"
      else
        all_revs="$all_revs | ($revs)"
      fi
    done

    if jj -R "$jj_repo" log --no-graph -r "$all_revs" -T '"x"' | grep -q x; then
      for i in "${!jj_names[@]}"; do
        name=${jj_names[$i]}
        revs=${jj_revs[$i]}
        count=$(jj -R "$jj_repo" log --no-graph -r "$revs" -T '"x\n"' | wc -l)
        [ "$count" -eq 0 ] || die "workspace '$name' holds $count unlanded commits; run 'agent-checkout land $name' in the main workspace"
      done
    fi

    jj -R "$jj_repo" workspace forget "${jj_names[@]}" >&2
    if [ "${#abandon_revs[@]}" -gt 0 ]; then
      jj -R "$jj_repo" abandon "${abandon_revs[@]}" >&2
    fi
    rm_paths+=("${jj_paths[@]}")
  fi

  for i in "${!git_paths[@]}"; do
    git -C "${git_repos[$i]}" worktree remove "${git_paths[$i]}" >&2
    if [ -n "${git_branches[$i]}" ] && ! git -C "${git_repos[$i]}" branch -d "${git_branches[$i]}" >&2; then
      printf 'agent-checkout: kept branch %s, which has unmerged commits\n' "${git_branches[$i]}" >&2
    fi
  done

  if [ "${#rm_paths[@]}" -gt 0 ]; then
    for path in "${rm_paths[@]}"; do
      rm -rf -- "$path" &
      pids+=($!)
    done
    for pid in "${pids[@]}"; do
      wait "$pid"
    done
  fi
}

jj_escape_template() {
  local s=$1
  s=${s//\\/\\\\}
  s=${s//\"/\\\"}
  printf '%s' "$s"
}

count_workspace_revs() {
  local repo=$1 all_revs="" tmpl="" esc revs idx i
  shift
  WS_COUNTS=()
  for revs in "$@"; do WS_COUNTS+=(0); done
  if [ "$#" -eq 0 ]; then
    return 0
  elif [ "$#" -eq 1 ]; then
    WS_COUNTS[0]=$(jj -R "$repo" --ignore-working-copy log --no-graph -r "$1" -T '"x\n"' | wc -l | tr -d ' ')
    return 0
  fi
  i=0
  for revs in "$@"; do
    esc=$(jj_escape_template "$revs")
    if [ -z "$all_revs" ]; then
      all_revs="($revs)"
    else
      all_revs="$all_revs | ($revs)"
      tmpl="$tmpl ++ "
    fi
    tmpl="${tmpl}if(self.contained_in(\"$esc\"), \"$i\n\", \"\")"
    i=$((i + 1))
  done
  while IFS= read -r idx; do
    if [ -n "$idx" ]; then
      WS_COUNTS[idx]=$((WS_COUNTS[idx] + 1))
    fi
  done < <(jj -R "$repo" --ignore-working-copy log --no-graph -r "$all_revs" -T "$tmpl")
}

land() {
  [ "$#" -gt 0 ] || usage
  local repo raw_target target path name branch rev revs count has_base base_lines
  local land_revset="" i p k ws_name ws_root land_n=0 has_conflicts=0
  local -a jj_names=() jj_paths=() jj_labels=() jj_revs=() jj_counts=() abandon_revs=() land_labels=()
  local -a ws_all_names=() ws_all_paths=() ws_all_norms=()
  local -a git_targets=() git_paths=() git_counts=()
  local -a pids=()
  local seen_jj="" seen_git=""
  repo=$(jj root 2>/dev/null) || die "land runs inside a JJ repository; in a Git-only repository use 'wt merge'"

  while IFS=$'\t' read -r ws_name ws_root; do
    [ -n "$ws_name" ] || continue
    ws_all_names+=("$ws_name")
    ws_all_paths+=("$ws_root")
    if [ -n "$ws_root" ] && [ -d "$ws_root" ]; then
      ws_all_norms+=("$(cd "$ws_root" 2>/dev/null && pwd -P || printf '%s' "$ws_root")")
    else
      ws_all_norms+=("$ws_root")
    fi
  done < <(jj -R "$repo" workspace list -T 'name ++ "\t" ++ if(self.root(), self.root(), "") ++ "\n"' 2>/dev/null)

  for raw_target in "$@"; do
    target=$raw_target
    path=""
    name=""
    if [ -d "$target" ]; then
      path=$(cd "$target" && pwd -P)
      for k in "${!ws_all_names[@]}"; do
        if [ -n "${ws_all_norms[$k]}" ] && [ "${ws_all_norms[$k]}" = "$path" ]; then
          name=${ws_all_names[$k]}
          target=$name
          break
        fi
      done
      if [ -z "$name" ] && name=$(workspace_name_at "$path"); then
        target=$name
      fi
    else
      for k in "${!ws_all_names[@]}"; do
        if [ "${ws_all_names[$k]}" = "$target" ]; then
          name=$target
          path=${ws_all_paths[$k]}
          if [ -z "$path" ]; then
            path=$(jj -R "$repo" --ignore-working-copy workspace root --name "$target" 2>/dev/null || true)
          fi
          break
        fi
      done
    fi

    if [ -n "$name" ] || path=$(jj -R "$repo" --ignore-working-copy workspace root --name "$target" 2>/dev/null); then
      name=$target
      case " $seen_jj " in
        *" $name "*) continue ;;
      esac
      seen_jj="$seen_jj $name"
      [ "$path" != "$repo" ] || die "cannot land current workspace '$name' into itself"
      jj -R "$path" status >/dev/null
      jj_names+=("$name")
      jj_paths+=("$path")
      jj_labels+=("$target")
    else
      if [ -d "$target" ]; then
        path=$(cd "$target" && pwd -P)
        [ -z "$(git -C "$path" status --porcelain)" ] || die "$path has uncommitted changes; commit them there first"
        branch=$(git -C "$path" branch --show-current)
        if [ -z "$branch" ]; then
          branch=land/$(basename "$path")
          git -C "$path" branch -f "$branch" HEAD
        fi
        target=$branch
      fi
      case " $seen_git " in
        *" $target "*) continue ;;
      esac
      seen_git="$seen_git $target"
      git_targets+=("$target")
      git_paths+=("$path")
    fi
  done

  if [ "${#git_targets[@]}" -gt 0 ]; then
    jj -R "$repo" git import >&2
    for i in "${!git_targets[@]}"; do
      target=${git_targets[$i]}
      jj -R "$repo" --ignore-working-copy log --no-graph -r "bookmarks(exact:\"$target\")" -T '"x"' | grep -q x || die "no JJ workspace, Git branch, or checkout named '$target'"
      p=${git_paths[$i]}
      if [ -z "$p" ]; then
        p=$(git -C "$repo" worktree list --porcelain | awk -v b="branch refs/heads/$target" '/^worktree /{p=substr($0, 10)} $0 == b {print p}')
        [ -z "$p" ] || [ -z "$(git -C "$p" status --porcelain)" ] || die "$p has uncommitted changes; commit them there first"
        git_paths[i]=$p
      fi
    done
  fi

  if [ "${#jj_names[@]}" -gt 0 ]; then
    base_lines=$(list_base_names "$repo" 1)
    for i in "${!jj_names[@]}"; do
      name=${jj_names[$i]}
      has_base=0
      if [ -n "$base_lines" ] && printf '%s\n' "$base_lines" | grep -qxF "agent-base: $name"; then
        has_base=1
        abandon_revs+=("($(base_revset "$name"))::")
      fi
      jj_revs+=("$(workspace_work "$repo" "$name" "@" "$has_base")")
    done

    count_workspace_revs "$repo" "${jj_revs[@]}"
    jj_counts=("${WS_COUNTS[@]}")

    for i in "${!jj_names[@]}"; do
      if [ "${jj_counts[$i]}" -gt 0 ]; then
        land_n=$((land_n + 1))
        land_labels+=("${jj_labels[$i]}")
        if [ -z "$land_revset" ]; then
          land_revset="(${jj_revs[$i]})"
        else
          land_revset="$land_revset | (${jj_revs[$i]})"
        fi
      fi
    done

    if [ "$land_n" -gt 0 ]; then
      jj -R "$repo" rebase -r "$land_revset" --insert-before @ >&2
      if [ "$land_n" -gt 1 ] && [ "$(jj -R "$repo" --ignore-working-copy log --no-graph -r '@' -T 'parents.len()')" -gt 1 ]; then
        jj -R "$repo" new --no-edit --insert-before @ -m "land: ${land_labels[*]}" >&2
      fi
    fi

    jj -R "$repo" workspace forget "${jj_names[@]}" >&2
    for path in "${jj_paths[@]}"; do
      rm -rf -- "$path" &
      pids+=($!)
    done
    if [ "${#abandon_revs[@]}" -gt 0 ]; then
      jj -R "$repo" abandon "${abandon_revs[@]}" >&2
    fi
  fi

  for i in "${!git_targets[@]}"; do
    target=${git_targets[$i]}
    rev="bookmarks(exact:\"$target\")"
    revs="(::$rev ~ ::@) ~ empty()"
    count=$(jj -R "$repo" --ignore-working-copy log --no-graph -r "$revs" -T '"x\n"' | wc -l | tr -d ' ')
    git_counts+=("$count")
    if [ "$count" -gt 0 ]; then
      jj -R "$repo" rebase -r "$revs" --insert-before @ >&2
    fi
    p=${git_paths[$i]}
    if [ -n "$p" ] && [ "$p" != "$repo" ]; then
      # The rebase moved the checked-out branch, so its files now differ from HEAD.
      # The checkout was verified clean before the rebase.
      git -C "$repo" worktree remove --force "$p" >&2
    fi
  done

  if jj -R "$repo" --ignore-working-copy log --no-graph -r 'conflicts() & ::@' -T '"x"' | grep -q x; then
    has_conflicts=1
  fi

  for pid in ${pids[@]+"${pids[@]}"}; do
    wait "$pid"
  done

  for i in "${!jj_names[@]}"; do
    printf 'agent-checkout: landed %s commits from %s under @\n' "${jj_counts[$i]}" "${jj_labels[$i]}"
  done
  for i in "${!git_targets[@]}"; do
    printf 'agent-checkout: landed %s commits from %s under @\n' "${git_counts[$i]}" "${git_targets[$i]}"
  done
  if [ "$has_conflicts" -eq 1 ]; then
    printf 'agent-checkout: conflicts below @; inspect with: jj log -r "conflicts() & ::@"\n'
  fi
}

status() {
  local cwd=$PWD json=0 root base_lines i has_base
  local ws_name ws_root ws_is_empty ws_changed exists exists_s dirty clean state
  local -a ws_names=() ws_paths=() ws_exists=() ws_empties=() ws_files=() ws_revs=() ws_counts=()
  while [ "$#" -gt 0 ]; do
    case "$1" in
      --json)
        json=1
        shift
        ;;
      --cwd)
        [ "$#" -ge 2 ] || usage
        cwd=$2
        shift 2
        ;;
      --cwd=*)
        cwd=${1#--cwd=}
        shift
        ;;
      *)
        usage
        ;;
    esac
  done
  [ -d "$cwd" ] || die "cwd '$cwd' is not a directory"

  if root=$(jj -R "$cwd" root 2>/dev/null); then
    while IFS=$'\t' read -r ws_name ws_root ws_is_empty ws_changed; do
      [ -n "$ws_name" ] || continue
      [ "$ws_name" = default ] && continue
      if [ -z "$ws_root" ]; then
        ws_root=$(jj -R "$root" --ignore-working-copy workspace root --name "$ws_name" 2>/dev/null || true)
      fi
      if [ -n "$ws_root" ] && [ -d "$ws_root" ]; then
        exists=1
      else
        exists=0
      fi
      ws_names+=("$ws_name")
      ws_paths+=("$ws_root")
      ws_exists+=("$exists")
      ws_empties+=("$ws_is_empty")
      ws_files+=("${ws_changed:-0}")
    done < <(jj -R "$root" workspace list -T 'name ++ "\t" ++ if(self.root(), self.root(), "") ++ "\t" ++ target.empty() ++ "\t" ++ target.diff().files().len() ++ "\n"' 2>/dev/null)

    if [ "${#ws_names[@]}" -gt 0 ]; then
      base_lines=$(list_base_names "$root" 1)
      for i in "${!ws_names[@]}"; do
        ws_name=${ws_names[$i]}
        has_base=0
        if [ -n "$base_lines" ] && printf '%s\n' "$base_lines" | grep -qxF "agent-base: $ws_name"; then
          has_base=1
        fi
        ws_revs+=("$(workspace_work "$root" "$ws_name" "@" "$has_base")")
      done
      count_workspace_revs "$root" "${ws_revs[@]}"
      ws_counts=("${WS_COUNTS[@]}")
    fi
  elif root=$(git -C "$cwd" rev-parse --show-toplevel 2>/dev/null); then
    local common_dir main_root wt_path="" wt_head="" wt_branch="" line is_main=0 wt_count wt_files
    common_dir=$(git -C "$cwd" rev-parse --path-format=absolute --git-common-dir)
    main_root=$(dirname "$common_dir")
    if [ -d "$main_root" ]; then
      main_root=$(cd "$main_root" && pwd -P)
    fi
    while IFS= read -r line || [ -n "$line" ]; do
      case "$line" in
        worktree\ *)
          wt_path=${line#worktree }
          wt_head=""
          wt_branch=""
          is_main=0
          if [ "$wt_path" = "$main_root" ]; then is_main=1; fi
          ;;
        HEAD\ *)
          wt_head=${line#HEAD }
          ;;
        branch\ *)
          wt_branch=${line#branch refs/heads/}
          ;;
        "")
          if [ -n "$wt_path" ] && [ "$is_main" -eq 0 ]; then
            ws_name=${wt_branch:-$(basename "$wt_path")}
            if [ -d "$wt_path" ]; then
              exists=1
              wt_files=$(git -C "$wt_path" status --porcelain 2>/dev/null | wc -l | tr -d ' ')
            else
              exists=0
              wt_files=0
            fi
            if [ -n "$wt_head" ]; then
              wt_count=$(git -C "$main_root" rev-list --count "HEAD..$wt_head" 2>/dev/null || printf '0')
            else
              wt_count=0
            fi
            ws_names+=("$ws_name")
            ws_paths+=("$wt_path")
            ws_exists+=("$exists")
            ws_files+=("$wt_files")
            ws_counts+=("$wt_count")
            ws_empties+=("$([ "$wt_files" -eq 0 ] && printf true || printf false)")
          fi
          wt_path=""
          ;;
      esac
    done < <(git -C "$root" worktree list --porcelain; printf '\n')
  else
    die "'$cwd' is not inside a JJ or Git repository"
  fi

  if [ "$json" -eq 1 ] && [ "${#ws_names[@]}" -eq 0 ]; then
    printf '[]\n'
    return 0
  fi

  for i in "${!ws_names[@]}"; do
    if [ "${ws_files[$i]}" -gt 0 ] || [ "${ws_empties[$i]}" = false ]; then
      dirty=true
      clean=false
      state=dirty
    else
      dirty=false
      clean=true
      state=clean
    fi
    if [ "${ws_exists[$i]}" -eq 1 ]; then exists_s=true; else exists_s=false; fi
    if [ "$json" -eq 1 ]; then
      printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "${ws_names[$i]}" "${ws_paths[$i]}" "$exists_s" "${ws_counts[$i]}" "${ws_files[$i]}" "$dirty" "$clean"
    else
      printf '%s\t%s\t%s\t%s\t%s\t%s\n' \
        "${ws_names[$i]}" "${ws_paths[$i]}" "$exists_s" "${ws_counts[$i]}" "${ws_files[$i]}" "$state"
    fi
  done | if [ "$json" -eq 1 ]; then
    jq -Rsc 'split("\n")[:-1] | map(split("\t") | {name:.[0],path:.[1],exists:(.[2]=="true"),commits:(.[3]|tonumber),changed_files:(.[4]|tonumber),dirty:(.[5]=="true"),clean:(.[6]=="true")})'
  else
    cat
  fi
}

case "${1:-}" in
  create) create ;;
  create-many) shift; create_many "$@" ;;
  remove) remove ;;
  remove-many) shift; remove_many "$@" ;;
  land) shift; land "$@" ;;
  status) shift; status "$@" ;;
  *) usage ;;
esac
