#!/usr/bin/env bash
# The nix check passes the packaged binary; a local run uses the script beside this file.
set -u
TMP=$(cd "$(mktemp -d)" && pwd -P); trap 'rm -rf "$TMP"' EXIT
if [ -n "${1:-}" ]; then
  AC=$1
else
  AC=$TMP/agent-checkout
  "${CC:-cc}" -O2 -std=c11 -o "$AC" "$(cd -- "$(dirname "$0")" >/dev/null && pwd -P)/../../../pkgs/claude-hooks/agent-checkout.c" -lpthread || exit 1
fi
export HOME=$TMP/home JJ_CONFIG=$TMP/jj.toml CLAUDE_SETTINGS=$TMP/settings.json
mkdir -p "$HOME"
printf '[user]\nname = "t"\nemail = "t@example.com"\n' >"$JJ_CONFIG"
git config --global user.name t; git config --global user.email t@example.com; git config --global init.defaultBranch main
printf '{"worktree":{"symlinkDirectories":["node_modules",".claude/skills"]}}' >"$CLAUDE_SETTINGS"
fail=0; n=0
ok() { n=$((n + 1)); if ! eval "$2" >/dev/null 2>&1; then fail=$((fail + 1)); printf 'FAIL: %s\n' "$1"; tail -3 "$TMP/err" 2>/dev/null; fi; }
hook() { jq -cn --arg n "$2" --arg d "$3" --arg p "$3" "$1" | "$AC" "$4" 2>"$TMP/err"; }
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
"$AC" land sub >/dev/null 2>&1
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
ok "land accepts a clean branch" '"$AC" land feat'
ok "land puts the branch commit under @" '[ "$(desc @-)" = "agy work" ]'
ok "land removes the Git worktree" '[ ! -e "$TMP/feat" ]'
git worktree add -q -b dirty "$TMP/dirty" HEAD >/dev/null 2>&1; echo d >"$TMP/dirty/d"
ok "land refuses a checkout with uncommitted changes" '! "$AC" land "$TMP/dirty"'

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
"$AC" land csub >/dev/null 2>&1
ok "clean @ land puts subagent commit under @" '[ "$(desc @-)" = "clean sub work" ] && [ "$(cat pe)" = pe ] && [ -f cs ]'
ok "clean @ land forgets workspace and deletes dir" '! jj workspace list -T "name ++ \"\n\"" | grep -qx csub && [ ! -e "$P" ]'

jj commit -m "clean again" >/dev/null 2>&1
P=$(hook '{name:$n,cwd:$d}' cidle "$C" create)
ok "clean @ unused create skips agent-base" '[ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'
echo pe2 >pe2; jj status >/dev/null 2>&1
ok "clean @ unused remove deletes workspace and keeps parent edit" 'hook "{worktree_path:\$p}" "" "$P" remove && [ ! -e "$P" ] && ! jj workspace list -T "name ++ \"\n\"" | grep -qx cidle && [ "$(cat pe2)" = pe2 ]'

jj commit -m "before batch" >/dev/null 2>&1
BATCH_OUT=$("$AC" create-many --cwd "$C" w1 w2 w3 w4 2>/dev/null)
ok "create-many prints 4 NAME<TAB>PATH lines" '[ "$(printf "%s\n" "$BATCH_OUT" | wc -l | tr -d " ")" -eq 4 ] && printf "%s\n" "$BATCH_OUT" | grep -qxF "$(printf "w1\t%s" "$TMP/cleanrepo.w1")" && printf "%s\n" "$BATCH_OUT" | grep -qxF "$(printf "w4\t%s" "$TMP/cleanrepo.w4")"'
ok "create-many creates all 4 dirs and symlinks without agent-base" '[ -L "$TMP/cleanrepo.w1/node_modules" ] && [ -L "$TMP/cleanrepo.w4/node_modules" ] && [ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'
for w in w1 w2 w3 w4; do
  (cd "$TMP/cleanrepo.$w" && echo "$w" >"$w.txt" && jj commit -m "$w work" >/dev/null 2>&1)
done
ok "workspace_name_at resolves across multiple active workspaces on remove refusal" '! hook "{worktree_path:\$p}" "" "$TMP/cleanrepo.w3" remove && [ -d "$TMP/cleanrepo.w3" ]'
P_PATH=$(hook '{name:$n,cwd:$d}' wpath "$C" create)
(cd "$P_PATH" && echo wp >wp.txt && jj commit -m "wpath work" >/dev/null 2>&1)
ok "workspace_name_at resolves by path on land with multiple active workspaces" '"$AC" land "$P_PATH" && ! jj workspace list -T "name ++ \"\n\"" | grep -qx wpath && [ ! -e "$P_PATH" ]'
"$AC" land w1 w2 w3 w4 >/dev/null 2>&1
ok "batch land puts all 4 commits under @ linearly" 'for w in w1 w2 w3 w4; do jj log --no-graph -r "::@" -T "description.first_line() ++ \"\n\"" | grep -qx "$w work" && [ -f "$w.txt" ] || exit 1; done && [ "$(jj log --no-graph -r "@" -T "parents.len()")" -eq 1 ]'
ok "batch land forgets all 4 workspaces and deletes all dirs" 'for w in w1 w2 w3 w4; do ! jj workspace list -T "name ++ \"\n\"" | grep -qx "$w" && [ ! -e "$TMP/cleanrepo.$w" ] || exit 1; done'
ok "batch land leaves zero agent-base commits" '[ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'

echo dirty >dw; jj status >/dev/null 2>&1
"$AC" create-many --cwd "$C" d1 d2 >/dev/null 2>&1
ok "dirty @ create-many copies uncommitted work" '[ "$(cat "$TMP/cleanrepo.d1/dw")" = dirty ] && [ "$(cat "$TMP/cleanrepo.d2/dw")" = dirty ]'
(cd "$TMP/cleanrepo.d1" && echo 1 >d1.txt && jj commit -m "d1 work" >/dev/null 2>&1)
(cd "$TMP/cleanrepo.d2" && echo 2 >d2.txt && jj commit -m "d2 work" >/dev/null 2>&1)
"$AC" land d1 d2 >/dev/null 2>&1
ok "dirty @ batch land lands commits, keeps wip, abandons bases" 'jj log --no-graph -r "::@" -T "description.first_line() ++ \"\n\"" | grep -qx "d1 work" && jj log --no-graph -r "::@" -T "description.first_line() ++ \"\n\"" | grep -qx "d2 work" && [ "$(cat dw)" = dirty ] && [ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'

jj commit -m "before remove-many" >/dev/null 2>&1
"$AC" create-many --cwd "$C" r1 r2 r3 >/dev/null 2>&1
(cd "$TMP/cleanrepo.r2" && echo r2 >r2.txt && jj commit -m "r2 work" >/dev/null 2>&1)
ok "remove-many refuses when one workspace has unlanded commits" '! "$AC" remove-many "$TMP/cleanrepo.r1" "$TMP/cleanrepo.r2" "$TMP/cleanrepo.r3"'
ok "refused remove-many keeps all directories" '[ -d "$TMP/cleanrepo.r1" ] && [ -d "$TMP/cleanrepo.r2" ] && [ -d "$TMP/cleanrepo.r3" ]'
"$AC" land r2 >/dev/null 2>&1
ok "remove-many removes all clean workspaces" '"$AC" remove-many "$TMP/cleanrepo.r1" "$TMP/cleanrepo.r3" && [ ! -e "$TMP/cleanrepo.r1" ] && [ ! -e "$TMP/cleanrepo.r3" ] && ! jj workspace list -T "name ++ \"\n\"" | grep -qx r1 && ! jj workspace list -T "name ++ \"\n\"" | grep -qx r3'

M=$TMP/multirepo; jj git init --colocate "$M" >/dev/null 2>&1; cd "$M" || exit 1
echo base >f; printf 'node_modules/\n.env\n' >.gitignore; mkdir node_modules; echo s >.env; printf '.env\n' >.worktreeinclude
jj commit -m base >/dev/null 2>&1; echo wip >wip.txt; jj status >/dev/null 2>&1
ok "status --json returns [] when no non-default workspaces exist" '[ "$("$AC" status --json --cwd "$M" | jq -r "length")" -eq 0 ]'
"$AC" create-many --cwd "$M" m1 m2 m3 m4 >/dev/null 2>&1
(cd "$TMP/multirepo.m1" && echo 1a >m1a.txt && jj commit -m "m1 c1" >/dev/null 2>&1 && echo 1b >m1b.txt && jj commit -m "m1 c2" >/dev/null 2>&1 && echo d >m1_dirty.txt && jj status >/dev/null 2>&1)
(cd "$TMP/multirepo.m2" && echo 2a >m2a.txt && jj commit -m "m2 c1" >/dev/null 2>&1 && echo 2b >m2b.txt && jj commit -m "m2 c2" >/dev/null 2>&1)
(cd "$TMP/multirepo.m3" && echo 3a >m3a.txt && jj commit -m "m3 c1" >/dev/null 2>&1)
STATUS_JSON=$("$AC" status --json --cwd "$M")
ok "status --json lists all 4 non-default JJ workspaces" '[ "$(printf "%s" "$STATUS_JSON" | jq -r "length")" -eq 4 ] && ! printf "%s" "$STATUS_JSON" | jq -e ".[] | select(.name == \"default\")"'
ok "status --json reports multi-commit counts and dirty/clean state" 'printf "%s" "$STATUS_JSON" | jq -e "(.[] | select(.name == \"m1\") | (.exists == true and .commits == 3 and .changed_files == 1 and .dirty == true and .clean == false)) and (.[] | select(.name == \"m2\") | (.exists == true and .commits == 2 and .changed_files == 0 and .dirty == false and .clean == true)) and (.[] | select(.name == \"m3\") | (.exists == true and .commits == 1 and .clean == true)) and (.[] | select(.name == \"m4\") | (.exists == true and .commits == 0 and .changed_files == 0 and .dirty == false and .clean == true))"'
STATUS_TSV=$("$AC" status --cwd "$M")
ok "status TSV lists workspace state lines" '[ "$(printf "%s\n" "$STATUS_TSV" | wc -l | tr -d " ")" -eq 4 ] && printf "%s\n" "$STATUS_TSV" | grep -q "^m1	.*	true	3	1	dirty$" && printf "%s\n" "$STATUS_TSV" | grep -q "^m4	.*	true	0	0	clean$"'
LAND_OUT=$("$AC" land m1 m2 m3 m4 2>/dev/null)
ok "dirty @ multi-commit batch land with empty workspace preserves chains and wip" 'printf "%s\n" "$LAND_OUT" | grep -qx "agent-checkout: landed 3 commits from m1 under @" && printf "%s\n" "$LAND_OUT" | grep -qx "agent-checkout: landed 2 commits from m2 under @" && printf "%s\n" "$LAND_OUT" | grep -qx "agent-checkout: landed 1 commits from m3 under @" && printf "%s\n" "$LAND_OUT" | grep -qx "agent-checkout: landed 0 commits from m4 under @" && [ -f m1a.txt ] && [ -f m1b.txt ] && [ -f m1_dirty.txt ] && [ -f m2a.txt ] && [ -f m2b.txt ] && [ -f m3a.txt ] && [ "$(cat wip.txt)" = wip ] && [ "$(jj log --no-graph -r "@" -T "parents.len()")" -eq 1 ] && [ -n "$(jj log --no-graph -r "description(exact:\"m1 c1\\n\")::description(exact:\"m1 c2\\n\") & ::@" -T change_id)" ] && [ -n "$(jj log --no-graph -r "description(exact:\"m2 c1\\n\")::description(exact:\"m2 c2\\n\") & ::@" -T change_id)" ] && [ -z "$(jj log --no-graph -r "description(substring:\"agent-base\")" -T change_id)" ]'
ok "multi-worker create-many and batch land leave zero jj op-store divergence" '! jj op log --no-graph -n 40 -T "description" | grep -qiE "concurrent|reconcile|divergent"'

"$AC" create-many --cwd "$M" gone >/dev/null 2>&1
rm -rf "$TMP/multirepo.gone"
ok "status --json reports exists=false when workspace directory is missing" '"$AC" status --json --cwd "$M" | jq -e ".[] | select(.name == \"gone\") | (.exists == false)"'

K=$TMP/conflictrepo; jj git init --colocate "$K" >/dev/null 2>&1; cd "$K" || exit 1
echo orig >shared.txt; jj commit -m init >/dev/null 2>&1
"$AC" create-many --cwd "$K" c1 c2 c3 >/dev/null 2>&1
(cd "$TMP/conflictrepo.c1" && echo "from c1" >shared.txt && jj commit -m "c1 work" >/dev/null 2>&1)
(cd "$TMP/conflictrepo.c2" && echo "from c2" >shared.txt && jj commit -m "c2 work" >/dev/null 2>&1)
(cd "$TMP/conflictrepo.c3" && echo "c3" >c3.txt && jj commit -m "c3 work" >/dev/null 2>&1)
CONFLICT_OUT=$("$AC" land c1 c2 c3 2>/dev/null)
ok "batch land detects conflicts below @ while landing non-conflicting files" 'printf "%s\n" "$CONFLICT_OUT" | grep -qxF "agent-checkout: conflicts below @; inspect with: jj log -r \"conflicts() & ::@\"" && [ -n "$(jj log --no-graph -r "conflicts() & ::@" -T change_id)" ] && [ -f c3.txt ] && [ ! -e "$TMP/conflictrepo.c1" ] && [ ! -e "$TMP/conflictrepo.c2" ] && [ ! -e "$TMP/conflictrepo.c3" ]'

N=$TMP/includerepo; jj git init --colocate "$N" >/dev/null 2>&1; cd "$N" || exit 1
echo base >f; printf 'sub/\nnested/\n' >.gitignore; mkdir -p sub/dir nested; printf '\000\001\376\377binary-asset\n' >sub/dir/asset.bin; echo "NESTED=secret" >nested/.env; printf 'sub/dir/\n**/.env\n' >.worktreeinclude
jj commit -m base >/dev/null 2>&1
"$AC" create-many --cwd "$N" i1 i2 >/dev/null 2>&1
ok "create-many clones nested .worktreeinclude files with intact bytes" 'cmp -s "$N/sub/dir/asset.bin" "$TMP/includerepo.i1/sub/dir/asset.bin" && cmp -s "$N/sub/dir/asset.bin" "$TMP/includerepo.i2/sub/dir/asset.bin" && cmp -s "$N/nested/.env" "$TMP/includerepo.i1/nested/.env" && cmp -s "$N/nested/.env" "$TMP/includerepo.i2/nested/.env"'
echo "mutated" >"$TMP/includerepo.i1/sub/dir/asset.bin"
ok "cloned nested .worktreeinclude file is independent from source and sibling" '! cmp -s "$N/sub/dir/asset.bin" "$TMP/includerepo.i1/sub/dir/asset.bin" && cmp -s "$N/sub/dir/asset.bin" "$TMP/includerepo.i2/sub/dir/asset.bin"'

# Git-only repository: wt when installed, plain git worktree otherwise. Both use the sibling path.
G=$TMP/gitrepo; git init -q "$G"; git -C "$G" commit -q --allow-empty -m init
P=$(hook '{name:$n,cwd:$d}' gsub "$G" create)
ok "git create prints the sibling path" '[ "$P" = "$TMP/gitrepo.gsub" ] && [ -d "$P" ]'
ok "git remove deletes the worktree and its merged branch" 'hook "{worktree_path:\$p}" "" "$P" remove && [ ! -e "$P" ] && ! git -C "$G" rev-parse -q --verify gsub'
"$AC" create-many --cwd "$G" gclean gdirty >/dev/null 2>&1
(cd "$TMP/gitrepo.gclean" && echo gc >gc.txt && git add gc.txt && git commit -qm "gclean work")
echo gd >"$TMP/gitrepo.gdirty/gd.txt"
GIT_STATUS=$("$AC" status --json --cwd "$G")
ok "status --json reports git worktrees with commits and dirty/clean state" 'printf "%s" "$GIT_STATUS" | jq -e "(.[] | select(.name == \"gclean\") | (.exists == true and .commits == 1 and .changed_files == 0 and .dirty == false and .clean == true)) and (.[] | select(.name == \"gdirty\") | (.exists == true and .commits == 0 and .changed_files == 1 and .dirty == true and .clean == false))"'
ok "create rejects a name with a slash" '! hook "{name:\$n,cwd:\$d}" "../x" "$G" create'

printf '%d/%d agent-checkout checks passed\n' "$((n - fail))" "$n"
[ "$fail" -eq 0 ]
