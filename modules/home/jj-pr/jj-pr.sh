usage() {
  cat <<'EOF'
Usage: jj pr [NAME] [-r REV] [-m MSG] [-F FILE] [-t TITLE] [-B BASE] [--draft] [--land [--wait]] [-n] [-- PATHS...]

Push REV under bookmark NAME, then open its GitHub pull request or update the
open one. Rerun it after every rewrite; it pushes and updates again.

  NAME           PR bookmark. Defaults to the one bookmark already on REV.
  -r REV         Head commit of the PR. Defaults to NAME's bookmark when it
                 exists, else @-. Pass -r to move an existing bookmark forward.
  -m MSG         Commit working copy @ before opening the PR. With PATHS, commit
                 only those paths and leave the rest in @.
  -F FILE        PR body. Required to open; replaces the body on update.
  -t TITLE       PR title. Defaults to REV's subject when the PR has one commit.
  -B BASE        Base branch. Defaults to the nearest pushed bookmark below REV,
                 else trunk. An open PR is retargeted to it.
  --draft        Open as a draft.
  --land         Merge the PR into BASE, fetch, and advance @ onto BASE. Edits
                 left in @ move onto BASE with it.
  --wait         With --land, merge only after the PR's checks pass. A failed
                 check leaves the PR open.
  -n, --dry-run  Print the plan and the diff to read. Push nothing.
EOF
}

die() {
  printf 'jj pr: %s\n' "$1" >&2
  exit 1
}
j() {
  jj --no-pager --color=never "$@"
}
commit_ids() {
  j log -r "$1" --no-graph -T 'commit_id ++ "\n"'
}
line_count() {
  if [ -z "$1" ]; then echo 0; else wc -l <<<"$1" | tr -d ' '; fi
}
on_remote() {
  [ -n "$(commit_ids "remote_bookmarks(exact:\"$1\", exact:\"$remote\")")" ]
}
github_repo() {
  local remote=$1 url=$2 repo
  case "$url" in
    *github.com[:/]*) ;;
    *) die "remote $remote is not on GitHub: $url" ;;
  esac
  repo=${url#*github.com}
  repo=${repo#[:/]}
  repo=${repo%/}
  repo=${repo%.git}
  [[ "$repo" =~ ^[^/]+/[^/]+$ ]] || die "cannot read owner/repo from $url"
  echo "$repo"
}
nearest_pushed_bookmark_below() {
  local head_id=$1 own_bookmark=$2 candidates candidate
  while read -ra candidates; do
    for candidate in "${candidates[@]}"; do
      if [ "$candidate" != "$own_bookmark" ] && on_remote "$candidate"; then
        echo "$candidate"
        return
      fi
    done
  done < <(j log -r "(trunk()..$head_id-) & bookmarks()" --no-graph \
    -T 'local_bookmarks.map(|b| b.name()).join(" ") ++ "\n"')
}
merge_pr() {
  local number reply status
  number=$(gh pr view "$name" -R "$repo" --json number -q .number)
  reply=$(gh api -X PUT "repos/$repo/pulls/$number/merge-async" \
    -f merge_method=merge -f merge_action=direct_merge) ||
    die "GitHub refused to merge $name; the PR stays open: $reply"
  for _ in {1..120}; do
    status=$(jq -r .status <<<"$reply")
    case "$status" in
      merged) return ;;
      pending) ;;
      *) die "merge of $name ended $status: $(jq -r '.details.message // .message // empty' <<<"$reply")" ;;
    esac
    sleep 5
    reply=$(gh api "repos/$repo/pulls/$number/merge-async/$(jq -r .details.uuid <<<"$reply")") ||
      die "cannot read the merge result of $name: $reply"
  done
  die "merge of $name is still pending after 10 minutes; check the PR"
}

name="" rev="" body="" title="" base="" msg="" rev_set=false title_set=false draft=false land=false wait=false dry_run=false
paths=()
while [ "$#" -gt 0 ]; do
  case "$1" in
    --) shift; paths=("$@"); break ;;
    -r | -F | -t | -B | -m)
      [ "$#" -ge 2 ] || die "$1 needs a value"
      case "$1" in
        -r) rev=$2 rev_set=true ;;
        -F) body=$2 ;;
        -t) title=$2 title_set=true ;;
        -B) base=$2 ;;
        -m) msg=$2 ;;
      esac
      shift 2
      ;;
    --draft) draft=true; shift ;;
    --land | --merge) land=true; shift ;;
    --wait) wait=true; shift ;;
    -n | --dry-run) dry_run=true; shift ;;
    -h | --help) usage; exit 0 ;;
    -*) usage >&2; exit 2 ;;
    *)
      [ -z "$name" ] || { usage >&2; exit 2; }
      name=$1
      shift
      ;;
  esac
done
[ -z "$body" ] || [ -f "$body" ] || die "no body file at $body"
if $land && $draft; then
  die "cannot land a draft PR"
fi
if $wait && ! $land; then
  die "--wait needs --land"
fi
[ "${#paths[@]}" -eq 0 ] || [ -n "$msg" ] || die "paths need -m MSG"

if [ -n "$msg" ]; then
  if [ -n "$(commit_ids "@ & ~empty()")" ]; then
    j commit -m "$msg" "${paths[@]}"
  elif [ -n "$(commit_ids "@- & ~trunk()")" ]; then
    j describe -r @- -m "$msg"
  fi
fi

remote=$(j config get git.push 2>/dev/null) || remote=origin
url=$(git --git-dir "$(j git root)" config --get "remote.$remote.url") || die "no remote named $remote"
repo=$(github_repo "$remote" "$url")

if ! $rev_set; then
  rev=@-
  if [ -n "$name" ] && [ -n "$(commit_ids "bookmarks(exact:\"$name\")")" ]; then
    rev=$name
  fi
fi
head_id=$(commit_ids "$rev") || die "cannot resolve $rev"
[ "$(line_count "$head_id")" -eq 1 ] || die "$rev must name exactly one commit"

trunk_id=$(commit_ids 'trunk()')
trunk_name=$(j log -r 'trunk()' --no-graph \
  -T "remote_bookmarks.filter(|b| b.remote() == \"$remote\").map(|b| b.name()).join(\" \")")
for candidate in main master trunk; do
  if [[ " $trunk_name " == *" $candidate "* ]]; then
    trunk_name=$candidate
    break
  fi
done
trunk_name=${trunk_name%% *}

[ -n "$(commit_ids "trunk()..$head_id")" ] ||
  die "$rev is already in trunk. Commit the work out of @ first (jj commit), or pass -r"
unready=$(j log -r "(trunk()..$head_id) & (description(exact:\"\") | conflicts())" --no-graph \
  -T 'change_id.short(8) ++ "\n"')
[ -z "$unready" ] || die "describe or resolve these commits first: ${unready//$'\n'/ }"

if [ -z "$name" ]; then
  name=$(j log -r "$head_id" --no-graph -T 'local_bookmarks.map(|b| b.name()).join(" ")')
  case "$name" in
    "") die "name the PR bookmark: jj pr NAME" ;;
    *" "*) die "$rev has several bookmarks ($name); name one" ;;
  esac
fi

bookmark_id=$(commit_ids "bookmarks(exact:\"$name\")")
if [ -z "$bookmark_id" ]; then
  action=create
elif [ "$(line_count "$bookmark_id")" -gt 1 ]; then
  die "bookmark $name is conflicted; resolve it with jj bookmark set"
elif [ "$bookmark_id" = "$head_id" ]; then
  action=keep
elif [ -n "$(commit_ids "$bookmark_id & ::$head_id")" ]; then
  action=move
else
  die "bookmark $name is at ${bookmark_id:0:12}, not below $rev; move it yourself with jj bookmark move"
fi
track=false
if [ "$action" != create ] && ! on_remote "$name"; then
  track=true
fi

if [ -z "$base" ]; then
  base=$(nearest_pushed_bookmark_below "$head_id" "$name")
  base=${base:-$trunk_name}
  [ -n "$base" ] || die "found no trunk branch on $remote; pass -B BASE"
fi
if [ "$base" = "$trunk_name" ]; then
  base_id=$trunk_id
else
  base_id=$(commit_ids "bookmarks(exact:\"$base\")")
  [ -n "$base_id" ] || base_id=$(commit_ids "remote_bookmarks(exact:\"$base\", exact:\"$remote\")")
  [ "$(line_count "$base_id")" -eq 1 ] || die "cannot resolve base bookmark $base"
fi

commits=$(j log -r "$base_id..$head_id" --no-graph \
  -T 'change_id.short(8) ++ " " ++ description.first_line() ++ "\n"')
count=$(line_count "$commits")
[ "$count" -gt 0 ] || die "nothing between $base and $rev"
if ! $title_set && [ "$count" -eq 1 ]; then
  title=$(j log -r "$head_id" --no-graph -T 'description.first_line()')
fi

pr=$(gh pr list -R "$repo" --head "$name" --state open --json url,baseRefName)
pr_url=$(jq -r '.[0].url // empty' <<<"$pr")
pr_base=$(jq -r '.[0].baseRefName // empty' <<<"$pr")

case $action in
  create) bookmark_plan="create bookmark" ;;
  move) bookmark_plan="move bookmark from ${bookmark_id:0:12}" ;;
  keep) bookmark_plan="bookmark in place" ;;
esac
if $track; then
  bookmark_plan="$bookmark_plan, track on $remote"
fi
if [ -z "$pr_url" ]; then
  pr_plan="open new"
elif [ "$pr_base" != "$base" ]; then
  pr_plan="update $pr_url, retarget $pr_base -> $base"
else
  pr_plan="update $pr_url"
fi
printf 'repo     %s\nhead     %s -> %s (%s)\nbase     %s\ntitle    %s\npr       %s\ncommits\n' \
  "$repo" "$name" "${head_id:0:12}" "$bookmark_plan" "$base" "${title:-(pass -t TITLE)}" "$pr_plan"
while IFS= read -r commit; do
  printf '  %s\n' "$commit"
done <<<"$commits"
printf 'diff     jj diff --from %s --to %s\n' "${base_id:0:12}" "${head_id:0:12}"
if [ -n "$(commit_ids "@ & ~empty() & ~::$head_id")" ]; then
  printf 'note     @ has changes outside this PR\n'
fi
if ! $rev_set && [ "$rev" = "$name" ] && [ -n "$(commit_ids "@- & $head_id:: & ~$head_id")" ]; then
  printf 'note     @- is above %s; pass -r @- to include it\n' "$name"
fi
if $land; then
  printf 'land     merge into %s, fetch, and advance @\n' "$base"
fi
if $wait; then
  printf 'wait     merge only after the checks pass\n'
fi
if $dry_run; then
  exit 0
fi

if [ -z "$pr_url" ]; then
  [ -n "$body" ] || die "opening a PR needs a body: -F FILE"
  [ -n "$title" ] || die "the PR has $count commits; pass -t TITLE"
fi
if command -v doc-lock >/dev/null; then
  doc-lock range "$base_id" "$head_id" || die "doc-lock refused the changes above; nothing was pushed"
fi
root=$(j workspace root)
if [ -f "$root/hk.pkl" ] && [ "${HK:-1}" != 0 ] && command -v hk >/dev/null; then
  hk check --cd "$root" --stash none --from-ref "$base_id" --to-ref "$head_id" ||
    die "hk check failed on $base..$rev; nothing was pushed"
fi

if [ "$action" = move ]; then
  j bookmark move "exact:$name" --to "$head_id"
fi
if $track; then
  j bookmark track "exact:$name" --remote "exact:$remote"
fi
if [ "$action" = create ]; then
  j git push --remote "$remote" --named "$name=$head_id"
else
  j git push --remote "$remote" --bookmark "exact:$name"
fi

if [ -z "$pr_url" ]; then
  create_args=(pr create -R "$repo" --head "$name" --base "$base" --title "$title" --body-file "$body")
  if $draft; then
    create_args+=(--draft)
  fi
  gh "${create_args[@]}"
else
  edit_args=()
  if [ -n "$body" ]; then
    edit_args+=(--body-file "$body")
  fi
  if $title_set; then
    edit_args+=(--title "$title")
  fi
  if [ "$pr_base" != "$base" ]; then
    edit_args+=(--base "$base")
  fi
  if [ "${#edit_args[@]}" -gt 0 ]; then
    gh pr edit "$name" -R "$repo" "${edit_args[@]}"
  else
    printf '%s\n' "$pr_url"
  fi
fi

if $wait; then
  # GitHub registers a new PR's checks a few seconds after it opens.
  registered=0
  for _ in 1 2 3 4 5 6 7 8 9 10 11 12; do
    registered=$(gh pr checks "$name" -R "$repo" --json name -q length 2>/dev/null || echo 0)
    [ "$registered" -eq 0 ] || break
    sleep 5
  done
  [ "$registered" -gt 0 ] || die "no checks appeared on $name; the PR stays open. Land it with --land alone"
  gh pr checks "$name" -R "$repo" --watch --fail-fast ||
    die "checks failed on $name; the PR stays open"
  unpassed=$(gh pr checks "$name" -R "$repo" --json name,bucket \
    -q '.[] | select(.bucket != "pass" and .bucket != "skipping") | "\(.name) (\(.bucket))"') ||
    die "cannot read the checks on $name; the PR stays open"
  [ -z "$unpassed" ] || die "checks did not pass on $name: ${unpassed//$'\n'/, }; the PR stays open"
fi
if $land; then
  merge_pr
  j git fetch --remote "$remote"
  if [ -n "$(commit_ids "remote_bookmarks(exact:\"$base\", exact:\"$remote\")")" ]; then
    j bookmark move "exact:$base" --to "exact:$base@$remote" --allow-backwards 2>/dev/null || true
  fi
  if [ -n "$(commit_ids "@ & ~empty() & ~::$head_id")" ]; then
    j rebase -r @ -d "$base"
  else
    j new "$base"
  fi
  j bookmark forget "exact:$name" 2>/dev/null || true
fi
