usage() {
  cat <<'EOF'
Usage:
  gh-repo-facts OWNER/REPO...
      Print one JSON line per repo. A missing repo, a repo without workflows
      and a repo with issues disabled are normal results.
  gh-repo-facts create-branch OWNER/REPO BRANCH [SHA]
      Create BRANCH at SHA (default: head of the default branch). Looks for
      the branch before every attempt, so a retry is safe.

Exit codes: 0 done, 1 GitHub read or write failed, 2 bad arguments.
"missing" also covers private repos the current gh login cannot see.
EOF
}

attempts=3
delay=${GH_REPO_FACTS_DELAY:-2}

die() {
  printf 'gh-repo-facts: %s\n' "$2" >&2
  exit "$1"
}

check_repo() {
  [[ $1 =~ ^[A-Za-z0-9_-]+/[A-Za-z0-9._-]+$ ]] || die 2 "not an OWNER/REPO name: $1"
}

is_transient() {
  [[ $1 -ne 4 ]] && ! [[ $(<"$2") =~ HTTP\ 4[0-9][0-9] ]]
}

pause() {
  sleep "$((delay * $1))"
}

query() {
  local out=$1 repo=$2 text=$3 try status
  shift 3
  for ((try = 1; try <= attempts; try++)); do
    status=0
    gh api graphql -f query="$text" -f owner="${repo%%/*}" -f name="${repo#*/}" "$@" \
      >"$out" 2>"$out.err" || status=$?
    if jq -e '.data.repository != null and ((.errors // []) == [])' "$out" >/dev/null 2>&1; then
      return 0
    fi
    if jq -e '.data.repository == null and any(.errors[]?; .type == "NOT_FOUND")' "$out" >/dev/null 2>&1; then
      return 3
    fi
    is_transient "$status" "$out.err" || break
    ((try == attempts)) || pause "$try"
  done
  printf 'gh-repo-facts: %s: %s\n' "$repo" "$(tr '\n' ' ' <"$out.err")" >&2
  return 1
}

facts_query=$(
  cat <<'EOF'
query($owner: String!, $name: String!) {
  repository(owner: $owner, name: $name) {
    nameWithOwner isFork visibility hasIssuesEnabled viewerPermission
    parent { nameWithOwner }
    defaultBranchRef { name }
    licenseInfo { key }
    refs(refPrefix: "refs/heads/", first: 100) { totalCount nodes { name } }
    labels(first: 100) { totalCount nodes { name } }
    issues(first: 30, orderBy: {field: CREATED_AT, direction: DESC}) {
      totalCount nodes { number state title }
    }
    object(expression: "HEAD:.github/workflows") { ... on Tree { entries { name } } }
  }
}
EOF
)

branch_query=$(
  cat <<'EOF'
query($owner: String!, $name: String!, $ref: String!) {
  repository(owner: $owner, name: $name) {
    defaultBranchRef { target { oid } }
    ref(qualifiedName: $ref) { target { oid } }
  }
}
EOF
)

facts() {
  local out=$1 repo=$2 status=0
  query "$out" "$repo" "$facts_query" || status=$?
  case $status in
    0)
      jq -c '.data.repository | {
        repo: .nameWithOwner,
        state: "ok",
        fork: .isFork,
        parent: .parent.nameWithOwner,
        visibility,
        permission: .viewerPermission,
        default: .defaultBranchRef.name,
        license: .licenseInfo.key,
        workflows: ([.object.entries[]?.name] | if . == [] then "none" else . end),
        branch_count: .refs.totalCount,
        branches: [.refs.nodes[].name],
        label_count: .labels.totalCount,
        labels: [.labels.nodes[].name],
        issue_count: .issues.totalCount,
        issues: (if .hasIssuesEnabled then [.issues.nodes[] | "#\(.number) \(.state) \(.title)"] else "disabled" end)
      }' "$out" >"$out.line"
      ;;
    3) jq -cn --arg repo "$repo" '{repo: $repo, state: "missing"}' >"$out.line" ;;
    *) return 1 ;;
  esac
}

report() {
  local state=$1
  jq -cn --arg repo "$repo" --arg branch "$branch" --arg sha "$sha" --arg state "$state" \
    '{repo: $repo, branch: $branch, sha: $sha, state: $state}'
}

create_branch() {
  local repo=$1 branch=$2 sha=${3:-} out=$work/branch try status found posted=0
  for ((try = 1; try <= attempts + 1; try++)); do
    status=0
    query "$out" "$repo" "$branch_query" -f ref="refs/heads/$branch" || status=$?
    [[ $status -ne 3 ]] || die 1 "$repo: missing, or not visible to this gh login"
    [[ $status -eq 0 ]] || exit 1

    found=$(jq -r '.data.repository.ref.target.oid // empty' "$out")
    if [[ -n $found ]]; then
      [[ -z $sha || $found == "$sha" ]] || die 1 "$repo: $branch already exists at $found, not $sha"
      sha=$found
      if ((posted)); then report created; else report exists; fi
      return 0
    fi

    ((try <= attempts)) || break
    [[ -n $sha ]] || sha=$(jq -r '.data.repository.defaultBranchRef.target.oid // empty' "$out")
    [[ -n $sha ]] || die 1 "$repo: has no commits to branch from"

    posted=1
    status=0
    gh api -X POST "repos/$repo/git/refs" -f ref="refs/heads/$branch" -f sha="$sha" \
      >"$out.post" 2>"$out.post.err" || status=$?
    if [[ $status -eq 0 ]]; then
      report created
      return 0
    fi
    if ! is_transient "$status" "$out.post.err" && ! [[ $(<"$out.post.err") == *"already exists"* ]]; then
      break
    fi
    pause "$try"
  done
  die 1 "$repo: could not create $branch: $(tr '\n' ' ' <"$out.post.err")"
}

case ${1:-} in
  -h | --help)
    usage
    exit 0
    ;;
  "")
    usage >&2
    exit 2
    ;;
esac

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

if [[ $1 == create-branch ]]; then
  shift
  [[ $# -eq 2 || $# -eq 3 ]] || die 2 "create-branch needs OWNER/REPO BRANCH [SHA]"
  check_repo "$1"
  [[ -n $2 && $2 != refs/* ]] || die 2 "give the short branch name, not '$2'"
  [[ $# -eq 2 || $3 =~ ^[0-9a-f]{40}$ ]] || die 2 "SHA must be the full 40 characters: $3"
  create_branch "$@"
  exit 0
fi

for repo in "$@"; do check_repo "$repo"; done

pids=()
for repo in "$@"; do
  facts "$work/${#pids[@]}" "$repo" &
  pids+=("$!")
done

failed=0
for i in "${!pids[@]}"; do
  if wait "${pids[$i]}"; then cat "$work/$i.line"; else failed=1; fi
done
exit "$failed"
