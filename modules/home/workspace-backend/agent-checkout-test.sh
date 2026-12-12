#!/usr/bin/env bash
# The nix check passes the packaged binary; a local run uses the script beside this file.
set -u
AC=${1:-$(dirname "$0")/agent-checkout.sh}
TMP=$(cd "$(mktemp -d)" && pwd -P); trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home JJ_CONFIG=$TMP/jj.toml CLAUDE_SETTINGS=$TMP/settings.json
mkdir -p "$HOME"
printf '[user]\nname = "t"\nemail = "t@example.com"\n' >"$JJ_CONFIG"
git config --global user.name t; git config --global user.email t@example.com; git config --global init.defaultBranch main
printf '{"worktree":{"symlinkDirectories":["node_modules",".claude/skills"]}}' >"$CLAUDE_SETTINGS"
fail=0; n=0
ok() { n=$((n + 1)); if ! eval "$2" >/dev/null 2>&1; then fail=$((fail + 1)); printf 'FAIL: %s\n' "$1"; tail -3 "$TMP/err" 2>/dev/null; fi; }
hook() { jq -cn --arg n "$2" --arg d "$3" --arg p "$3" "$1" | bash "$AC" "$4" 2>"$TMP/err"; }
desc() { jj log --no-graph -r "$1" -T 'description.first_line() ++ "\n"'; }

# JJ: the subagent sees the parent's uncommitted work, stays usable while the parent edits, and lands under @.
R=$TMP/jjrepo; jj git init --colocate "$R" >/dev/null 2>&1; cd "$R" || exit 1
echo a >f; printf 'node_modules/\n.env\n.claude/\n' >.gitignore; mkdir -p node_modules .claude/skills; echo s >.env; printf '.env\n' >.worktreeinclude
jj commit -m base >/dev/null 2>&1; echo wip >w
P=$(hook '{name:$n,cwd:$d}' sub "$R" create)
ok "jj create prints the sibling path" '[ "$P" = "$TMP/jjrepo.sub" ]'
ok "jj create copies the parent's uncommitted file" '[ "$(cat "$P/w")" = wip ]'
ok "jj create links symlinkDirectories" '[ -L "$P/node_modules" ]'
ok "jj create links a nested symlinkDirectory whose parent is ignored" '[ -L "$P/.claude/skills" ]'
ok "jj create copies .worktreeinclude files" '[ "$(cat "$P/.env")" = s ]'
ok "jj create registers the workspace" 'jj workspace list -T "name ++ \"\n\"" | grep -qx sub'
echo more >>w; jj status >/dev/null 2>&1
ok "subagent workspace stays fresh after a parent edit" 'jj -R "$P" status'
(cd "$P" && echo x >s && jj commit -m "sub work" >/dev/null 2>&1)
ok "remove refuses a workspace with unlanded commits" '! hook "{worktree_path:\$p}" "" "$P" remove'
ok "refused remove keeps the directory" '[ -d "$P" ]'
bash "$AC" land sub >/dev/null 2>&1
ok "land puts the subagent commit under @" '[ "$(desc @-)" = "sub work" ]'
ok "land keeps the parent's working copy" '[ "$(cat w)" = "$(printf "wip\nmore")" ] && [ -f s ]'
ok "land forgets the workspace" '! jj workspace list -T "name ++ \"\n\"" | grep -qx sub'
ok "land deletes the directory" '[ ! -e "$P" ]'
ok "land abandons the base copy" '[ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'

P=$(hook '{name:$n,cwd:$d}' idle "$R" create)
ok "remove deletes an unused workspace" 'hook "{worktree_path:\$p}" "" "$P" remove && [ ! -e "$P" ]'
ok "remove forgets the workspace" '! jj workspace list -T "name ++ \"\n\"" | grep -qx idle'

# Git branch from a host's own worktree, as Antigravity subagents make.
git worktree add -q -b feat "$TMP/feat" HEAD >/dev/null 2>&1
(cd "$TMP/feat" && echo g >g && git add g && git commit -qm "agy work")
ok "land accepts a clean branch" 'bash "$AC" land feat'
ok "land puts the branch commit under @" '[ "$(desc @-)" = "agy work" ]'
ok "land removes the Git worktree" '[ ! -e "$TMP/feat" ]'
git worktree add -q -b dirty "$TMP/dirty" HEAD >/dev/null 2>&1; echo d >"$TMP/dirty/d"
ok "land refuses a checkout with uncommitted changes" '! bash "$AC" land "$TMP/dirty"'

C=$TMP/cleanrepo; jj git init --colocate "$C" >/dev/null 2>&1; cd "$C" || exit 1
echo a >f; printf 'node_modules/\n' >.gitignore; mkdir node_modules
jj commit -m cleanbase >/dev/null 2>&1
P=$(hook '{name:$n,cwd:$d}' csub "$C" create)
ok "clean @ create prints sibling path" '[ "$P" = "$TMP/cleanrepo.csub" ] && [ -L "$P/node_modules" ]'
ok "clean @ create skips agent-base commit" '[ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'
echo pe >pe; jj status >/dev/null 2>&1
ok "clean @ subagent stays fresh after parent edit" 'jj -R "$P" status'
(cd "$P" && echo cs >cs && jj commit -m "clean sub work" >/dev/null 2>&1)
ok "clean @ remove refuses workspace with unlanded commits" '! hook "{worktree_path:\$p}" "" "$P" remove'
bash "$AC" land csub >/dev/null 2>&1
ok "clean @ land puts subagent commit under @" '[ "$(desc @-)" = "clean sub work" ] && [ "$(cat pe)" = pe ] && [ -f cs ]'
ok "clean @ land forgets workspace and deletes dir" '! jj workspace list -T "name ++ \"\n\"" | grep -qx csub && [ ! -e "$P" ]'

jj commit -m "clean again" >/dev/null 2>&1
P=$(hook '{name:$n,cwd:$d}' cidle "$C" create)
ok "clean @ unused create skips agent-base" '[ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'
echo pe2 >pe2; jj status >/dev/null 2>&1
ok "clean @ unused remove deletes workspace and keeps parent edit" 'hook "{worktree_path:\$p}" "" "$P" remove && [ ! -e "$P" ] && ! jj workspace list -T "name ++ \"\n\"" | grep -qx cidle && [ "$(cat pe2)" = pe2 ]'

jj commit -m "before batch" >/dev/null 2>&1
BATCH_OUT=$(bash "$AC" create-many --cwd "$C" w1 w2 w3 w4 2>/dev/null)
ok "create-many prints 4 NAME<TAB>PATH lines" '[ "$(printf "%s\n" "$BATCH_OUT" | wc -l | tr -d " ")" -eq 4 ] && printf "%s\n" "$BATCH_OUT" | grep -qxF "$(printf "w1\t%s" "$TMP/cleanrepo.w1")" && printf "%s\n" "$BATCH_OUT" | grep -qxF "$(printf "w4\t%s" "$TMP/cleanrepo.w4")"'
ok "create-many creates all 4 dirs and symlinks without agent-base" '[ -L "$TMP/cleanrepo.w1/node_modules" ] && [ -L "$TMP/cleanrepo.w4/node_modules" ] && [ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'
for w in w1 w2 w3 w4; do
  (cd "$TMP/cleanrepo.$w" && echo "$w" >"$w.txt" && jj commit -m "$w work" >/dev/null 2>&1)
done
ok "workspace_name_at resolves across multiple active workspaces on remove refusal" '! hook "{worktree_path:\$p}" "" "$TMP/cleanrepo.w3" remove && [ -d "$TMP/cleanrepo.w3" ]'
P_PATH=$(hook '{name:$n,cwd:$d}' wpath "$C" create)
(cd "$P_PATH" && echo wp >wp.txt && jj commit -m "wpath work" >/dev/null 2>&1)
ok "workspace_name_at resolves by path on land with multiple active workspaces" 'bash "$AC" land "$P_PATH" && ! jj workspace list -T "name ++ \"\n\"" | grep -qx wpath && [ ! -e "$P_PATH" ]'
bash "$AC" land w1 w2 w3 w4 >/dev/null 2>&1
ok "batch land puts all 4 commits under @ linearly" 'for w in w1 w2 w3 w4; do jj log --no-graph -r "::@" -T "description.first_line() ++ \"\n\"" | grep -qx "$w work" && [ -f "$w.txt" ] || exit 1; done && [ "$(jj log --no-graph -r "@" -T "parents.len()")" -eq 1 ]'
ok "batch land forgets all 4 workspaces and deletes all dirs" 'for w in w1 w2 w3 w4; do ! jj workspace list -T "name ++ \"\n\"" | grep -qx "$w" && [ ! -e "$TMP/cleanrepo.$w" ] || exit 1; done'
ok "batch land leaves zero agent-base commits" '[ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'

echo dirty >dw; jj status >/dev/null 2>&1
bash "$AC" create-many --cwd "$C" d1 d2 >/dev/null 2>&1
ok "dirty @ create-many copies uncommitted work" '[ "$(cat "$TMP/cleanrepo.d1/dw")" = dirty ] && [ "$(cat "$TMP/cleanrepo.d2/dw")" = dirty ]'
(cd "$TMP/cleanrepo.d1" && echo 1 >d1.txt && jj commit -m "d1 work" >/dev/null 2>&1)
(cd "$TMP/cleanrepo.d2" && echo 2 >d2.txt && jj commit -m "d2 work" >/dev/null 2>&1)
bash "$AC" land d1 d2 >/dev/null 2>&1
ok "dirty @ batch land lands commits, keeps wip, abandons bases" 'jj log --no-graph -r "::@" -T "description.first_line() ++ \"\n\"" | grep -qx "d1 work" && jj log --no-graph -r "::@" -T "description.first_line() ++ \"\n\"" | grep -qx "d2 work" && [ "$(cat dw)" = dirty ] && [ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'

jj commit -m "before remove-many" >/dev/null 2>&1
bash "$AC" create-many --cwd "$C" r1 r2 r3 >/dev/null 2>&1
(cd "$TMP/cleanrepo.r2" && echo r2 >r2.txt && jj commit -m "r2 work" >/dev/null 2>&1)
ok "remove-many refuses when one workspace has unlanded commits" '! bash "$AC" remove-many "$TMP/cleanrepo.r1" "$TMP/cleanrepo.r2" "$TMP/cleanrepo.r3"'
ok "refused remove-many keeps all directories" '[ -d "$TMP/cleanrepo.r1" ] && [ -d "$TMP/cleanrepo.r2" ] && [ -d "$TMP/cleanrepo.r3" ]'
bash "$AC" land r2 >/dev/null 2>&1
ok "remove-many removes all clean workspaces" 'bash "$AC" remove-many "$TMP/cleanrepo.r1" "$TMP/cleanrepo.r3" && [ ! -e "$TMP/cleanrepo.r1" ] && [ ! -e "$TMP/cleanrepo.r3" ] && ! jj workspace list -T "name ++ \"\n\"" | grep -qx r1 && ! jj workspace list -T "name ++ \"\n\"" | grep -qx r3'

# Git-only repository: wt when installed, plain git worktree otherwise. Both use the sibling path.
G=$TMP/gitrepo; git init -q "$G"; git -C "$G" commit -q --allow-empty -m init
P=$(hook '{name:$n,cwd:$d}' gsub "$G" create)
ok "git create prints the sibling path" '[ "$P" = "$TMP/gitrepo.gsub" ] && [ -d "$P" ]'
ok "git remove deletes the worktree and its merged branch" 'hook "{worktree_path:\$p}" "" "$P" remove && [ ! -e "$P" ] && ! git -C "$G" rev-parse -q --verify gsub'
ok "create rejects a name with a slash" '! hook "{name:\$n,cwd:\$d}" "../x" "$G" create'

printf '%d/%d agent-checkout checks passed\n' "$((n - fail))" "$n"
[ "$fail" -eq 0 ]
