#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 10 ]; then
  echo "usage: claude-settings-ownership-test.sh CURRENT OLD NEW RETIRED-SEED-NEW WORKTRUNK DOJJO HOOKS-OLD HOOKS-NEW HOOKS-ASYNC HOOKS-DIRECT" >&2
  exit 2
fi
current=$1
old=$2
new=$3
retired_seed_new=$4
worktrunk=$5
dojjo=$6
hooks_old=$7
hooks_new=$8
hooks_async=$9
hooks_direct=${10}
work=$(mktemp -d "${TMPDIR:-/tmp}/claude-settings-ownership.XXXXXX")
trap 'rm -rf -- "$work"' EXIT

fail() {
  printf 'FAIL: %s\n' "$1" >&2
  exit 1
}

assert_json() {
  local filter=$1 file=$2 message=$3
  if ! jq -e "$filter" "$file" >/dev/null; then
    jq . "$file" >&2 || true
    fail "$message"
  fi
}

jq_in_place() {
  local file=$1 filter=$2
  jq "$filter" "$file" > "$work/jq-in-place.tmp"
  mv -- "$work/jq-in-place.tmp" "$file"
}

settings_in() {
  printf '%s\n' "$1/.claude/settings.json"
}

state_in() {
  printf '%s\n' "$1/.local/state/nix-config/claude-settings-ownership.json"
}

is_empty_dir() {
  [ -z "$(find "$1" -mindepth 1 -print -quit)" ]
}

# A dry run writes nothing: no HOME, settings.json, state, or temporary file.
dry_tmp="$work/fresh-dry-tmp"
mkdir -p "$dry_tmp"
dry_home="$work/fresh dry home"
[ ! -e "$dry_home" ] || fail "fresh dry-run home unexpectedly exists"
dry_log=$(TMPDIR="$dry_tmp" DRY_RUN=1 "$current" "$dry_home" 2>&1) \
  || fail "fresh dry run failed"
[ ! -e "$dry_home" ] || fail "fresh dry run created the home directory"
is_empty_dir "$dry_tmp" || fail "fresh dry run created a temporary file"
case "$dry_log" in
  *"would change keys"*"permissions"*) ;;
  *) fail "fresh dry run did not report changed settings keys: $dry_log" ;;
esac

# Seeding and the owned policy land in one write, so no run leaves a seed-only file.
fresh_home="$work/fresh-home"
"$current" "$fresh_home"
fresh_settings=$(settings_in "$fresh_home")
fresh_state=$(state_in "$fresh_home")
[ -f "$fresh_settings" ] || fail "first run did not create settings.json"
[ -f "$fresh_state" ] || fail "first run did not record owned keys"
assert_json '
  .model == "opus"
  and .permissions.allow == ["Bash(nix *)"]
  and .permissions.deny == ["Read(~/.ssh/**)"]
  and .permissions.defaultMode == "bypassPermissions"
  and .env.API_TIMEOUT_MS == "3000000"
  and .env.MISSING_DEFAULT == "filled-by-nix"
  and .enabledPlugins["parked@official"] == false
  and .autoMemoryEnabled == false
  and .autoDreamEnabled == false
  and .worktree.symlinkDirectories == ["node_modules", ".cache"]
  and .statusLine == {"type":"command","command":"$HOME/.claude/statusline"}
  and any(.hooks.PreToolUse[]; any(.hooks[]; .command == "$HOME/.claude/hooks/shell-guard.sh"))
' "$fresh_settings" "fresh seed and owned policy were not reconciled"
assert_json '
  any(.owned[]; .path == ["permissions", "allow"] and .value == ["Bash(nix *)"])
  and ([.owned[] | select(.path[0] == "env" or .path[0] == "hooks")] | length) == 0
' "$fresh_state" "state did not record only current owned paths"

# User values win for defaults, owned permission keys revert, and siblings,
# manual hooks, plugins, and worktree settings remain intact.
home="$work/home with spaces"
mkdir -p "$home/.claude"
settings=$(settings_in "$home")
state=$(state_in "$home")
cat > "$settings" <<'JSON'
{
  "model": "user-model",
  "permissions": {
    "allow": ["Bash(user-added)", "Bash(nix *)"],
    "deny": ["Read(/tmp/**)"],
    "ask": ["Edit(/tmp/**)"],
    "defaultMode": "default",
    "additionalDirectories": ["/work", "/scratch"]
  },
  "env": {
    "API_TIMEOUT_MS": "user-timeout",
    "BASH_DEFAULT_TIMEOUT_MS": "10000",
    "BASH_MAX_TIMEOUT_MS": "240000",
    "MISSING_DEFAULT": "",
    "NULL_DEFAULT": null,
    "FALSE_DEFAULT": false,
    "KEEP_ME": "user-value"
  },
  "skillOverrides": {
    "duplicate-skill": "on",
    "manual-skill": "on",
    "writing-great-skills": "on"
  },
  "enabledPlugins": {
    "parked@official": true,
    "kept@official": true,
    "user@market": false
  },
  "hooks": {
    "PreToolUse": [
      {"matcher":"Manual","hooks":[{"type":"command","command":"$HOME/.claude/hooks/manual.sh"}]}
    ],
    "PostToolUse": [
      {"matcher":"Wrong event","hooks":[{"type":"command","command":"$HOME/.claude/hooks/shell-guard.sh"}]},
      {"matcher":"Hand-added matcher","hooks":[{"type":"command","command":"$HOME/.claude/hooks/edit-batch-nudge.sh --user-argument"},{"type":"command","command":"$HOME/.claude/hooks/manual-post.sh"}]}
    ]
  },
  "autoMemoryEnabled": true,
  "autoDreamEnabled": true,
  "worktree": {"symlinkDirectories":["vendor"],"baseRef":"user-main"},
  "statusLine": {"type":"command","command":"bash $HOME/.claude/statusline-command.sh","padding":2}
}
JSON
"$current" "$home"
assert_json '
  .model == "user-model"
  and .permissions.allow == ["Bash(nix *)"]
  and .permissions.deny == ["Read(~/.ssh/**)"]
  and .permissions.ask == ["Read(~/Downloads/**)"]
  and .permissions.defaultMode == "bypassPermissions"
  and .permissions.additionalDirectories == ["/work", "/scratch"]
  and .env.API_TIMEOUT_MS == "user-timeout"
  and (.env | has("BASH_DEFAULT_TIMEOUT_MS") | not)
  and .env.BASH_MAX_TIMEOUT_MS == "240000"
  and .env.MISSING_DEFAULT == ""
  and (.env | has("NULL_DEFAULT")) and .env.NULL_DEFAULT == null
  and .env.FALSE_DEFAULT == false
  and .env.KEEP_ME == "user-value"
  and .skillOverrides["duplicate-skill"] == "off"
  and .skillOverrides["manual-skill"] == "on"
  and .skillOverrides["writing-great-skills"] == "on"
  and .enabledPlugins["parked@official"] == false
  and .enabledPlugins["kept@official"] == true
  and .enabledPlugins["user@market"] == false
  and .autoMemoryEnabled == false and .autoDreamEnabled == false
  and .worktree.symlinkDirectories == ["node_modules", ".cache"]
  and .worktree.baseRef == "user-main"
  and .statusLine == {"type":"command","command":"$HOME/.claude/statusline","padding":2}
' "$settings" "owned/default values or preserved siblings are wrong"
assert_json '
  ([.hooks.PreToolUse[] | .hooks[] | select(.command == "$HOME/.claude/hooks/shell-guard.sh")] | length) == 1
  and any(.hooks.PreToolUse[]; .matcher == "Manual" and any(.hooks[]; .command == "$HOME/.claude/hooks/manual.sh"))
  and ([.hooks.PostToolUse[] | .hooks[] | select(.command == "$HOME/.claude/hooks/edit-batch-nudge.sh" or ((.command // "") | startswith("$HOME/.claude/hooks/edit-batch-nudge.sh ")))] | length) == 1
  and any(.hooks.PostToolUse[]; .matcher == "Hand-added matcher" and any(.hooks[]; .command == "$HOME/.claude/hooks/edit-batch-nudge.sh --user-argument"))
  and any(.hooks.PostToolUse[]; any(.hooks[]; .command == "$HOME/.claude/hooks/manual-post.sh"))
' "$settings" "hook add rule removed manual hooks, duplicated a guard, or matched the wrong event"
assert_json '
  any(.owned[]; .path == ["skillOverrides", "duplicate-skill"] and .value == "off")
' "$state" "ownership state does not contain the hidden skill value"

# A null env parent counts as empty, so nested defaults still fill beneath it.
null_env_home="$work/null-env-home"
mkdir -p "$null_env_home/.claude"
printf '{"env":null}\n' > "$(settings_in "$null_env_home")"
"$current" "$null_env_home"
assert_json '
  .env.API_TIMEOUT_MS == "3000000"
  and .env.MISSING_DEFAULT == "filled-by-nix"
' "$(settings_in "$null_env_home")" "defaults were not filled beneath a null env parent"

# A semantically compliant but noncanonical file must stay byte-identical.
jq_in_place "$settings" .
cp "$settings" "$work/settings.before-noop"
cp "$state" "$work/state.before-noop"
"$current" "$home"
cmp -s "$work/settings.before-noop" "$settings" \
  || fail "already-correct settings were rewritten"
cmp -s "$work/state.before-noop" "$state" \
  || fail "already-current ownership state was rewritten"

# A dry run that finds a needed correction still writes nothing.
jq_in_place "$settings" '.permissions.allow = ["Bash(hand-edit)"]'
cp "$settings" "$work/settings.before-dry-run"
cp "$state" "$work/state.before-dry-run"
find "$home" -mindepth 1 -print | sort > "$work/home.before-dry-run"
dry_tmp="$work/existing-dry-tmp"
mkdir -p "$dry_tmp"
dry_log=$(TMPDIR="$dry_tmp" DRY_RUN=1 "$current" "$home" 2>&1) \
  || fail "existing-file dry run failed"
case "$dry_log" in
  *"permissions.allow"*) ;;
  *) fail "dry run did not name the changed permission key: $dry_log" ;;
esac
cmp -s "$work/settings.before-dry-run" "$settings" \
  || fail "dry run changed settings.json"
cmp -s "$work/state.before-dry-run" "$state" \
  || fail "dry run changed ownership state"
find "$home" -mindepth 1 -print | sort > "$work/home.after-dry-run"
cmp -s "$work/home.before-dry-run" "$work/home.after-dry-run" \
  || fail "existing dry run changed the home directory entries"
is_empty_dir "$dry_tmp" || fail "existing-file dry run created a temporary file"

# Stale cleanup removes an owned key only while it holds the value Nix wrote.
# A user's edit and unrelated sibling keys belong to the user.
retired_home="$work/retired-home"
"$old" "$retired_home"
retired_settings=$(settings_in "$retired_home")
retired_state=$(state_in "$retired_home")
jq_in_place "$retired_settings" '
  .skillOverrides["retired-edited"] = "on"
  | .skillOverrides["manual-skill"] = "on"
'
"$new" "$retired_home"
assert_json '
  (.skillOverrides | has("retired-unchanged") | not)
  and .skillOverrides["retired-edited"] == "on"
  and .skillOverrides["manual-skill"] == "on"
' "$retired_settings" "stale cleanup did not preserve edited values and siblings"
assert_json '
  ([.owned[] | select(.path == ["skillOverrides", "retired-unchanged"] or .path == ["skillOverrides", "retired-edited"])] | length) == 0
' "$retired_state" "retired paths remain in the ownership state"

# If settings.json is missing, the seed is not a live value eligible for stale
# cleanup. Retiring autoMemoryEnabled must leave the seed value in the new file.
retired_seed_home="$work/retired-seed-home"
retired_seed_settings=$(settings_in "$retired_seed_home")
retired_seed_state=$(state_in "$retired_seed_home")
"$current" "$retired_seed_home"
rm -- "$retired_seed_settings"
"$retired_seed_new" "$retired_seed_home"
assert_json '
  .autoMemoryEnabled == false
  and .worktree.symlinkDirectories == ["node_modules", ".cache"]
' "$retired_seed_settings" "recreating settings retired a seed value without a live file"
assert_json '
  ([.owned[] | select(.path == ["autoMemoryEnabled"])] | length) == 0
' "$retired_seed_state" "retired seeded key remains in ownership state"

# A backend switch removes only the marker hooks Nix installed. User hooks in the
# same events and groups, a hand-moved marker, and Worktrunk approvals belong to the user.
switch_home="$work/backend-switch-home"
switch_settings=$(settings_in "$switch_home")
approvals="$switch_home/.config/worktrunk/approvals.toml"
marker='$HOME/.claude/hooks/worktrunk-marker.sh'
mkdir -p "$switch_home/.claude" "$(dirname -- "$approvals")"
cat > "$switch_settings" <<'JSON'
{
  "hooks": {
    "Notification": [
      {"matcher":null,"hooks":[{"type":"command","command":"$HOME/.user/cc-event-hook.sh Notification"}]}
    ],
    "SubagentStop": [
      {"matcher":"","hooks":[{"type":"command","command":"$HOME/.claude/hooks/worktrunk-marker.sh waiting"}]}
    ]
  }
}
JSON
printf '[projects."github.com/example/repo"]\napproved-commands = ["make setup"]\n' > "$approvals"
cp "$approvals" "$work/approvals.before-switch"

count_hooks() {
  local event=$1 matcher=$2 command=$3
  jq --arg command "$command" --arg matcher "$matcher" --arg event "$event" '
    [(.hooks[$event] // [])[] | select(.matcher == $matcher) | .hooks[] | select(.command == $command)] | length
  ' "$switch_settings"
}
assert_each_marker_count() {
  local expected=$1 message=$2
  local event matcher argument
  while IFS='|' read -r event matcher argument; do
    [ "$(count_hooks "$event" "$matcher" "$marker $argument")" = "$expected" ] \
      || { jq . "$switch_settings" >&2; fail "$message: $event '$matcher' $argument"; }
  done <<'EOF'
UserPromptSubmit||working
Notification||waiting
PreToolUse|AskUserQuestion|waiting
PermissionRequest||waiting
Stop||waiting
SessionEnd||clear
EOF
}
assert_user_hooks() {
  assert_json '
    any(.hooks.Notification[]; .matcher == null and any(.hooks[]; .command == "$HOME/.user/cc-event-hook.sh Notification"))
    and any(.hooks.SubagentStop[]; any(.hooks[]; .command == "$HOME/.claude/hooks/worktrunk-marker.sh waiting"))
    and any(.hooks.PreToolUse[]; any(.hooks[]; .command == "$HOME/.claude/hooks/shell-guard.sh"))
    and any(.hooks.UserPromptSubmit[]; any(.hooks[]; .command == "$HOME/.user/prompt-log.sh"))
  ' "$switch_settings" "$1"
}

"$worktrunk" "$switch_home"
assert_each_marker_count 1 "Worktrunk generation did not register the marker exactly once"
# A user hook added beside a Nix marker in the same group must outlive it.
jq_in_place "$switch_settings" '
  .hooks.UserPromptSubmit |= map(
    if .matcher == "" then .hooks += [{"type":"command","command":"$HOME/.user/prompt-log.sh"}] else . end)
'
assert_user_hooks "Worktrunk generation removed a user hook"

dry_log=$(DRY_RUN=1 "$dojjo" "$switch_home" 2>&1) || fail "dojjo dry run failed"
case "$dry_log" in
  *"hooks.SessionEnd"*) ;;
  *) fail "dojjo dry run did not name the stale marker event: $dry_log" ;;
esac

# A marker variant the user wrote is not an exact Nix-owned entry.
jq_in_place "$switch_settings" \
  '.hooks.SessionEnd += [{"matcher":"","hooks":[{"type":"command","command":"$HOME/.claude/hooks/worktrunk-marker.sh clear --keep"}]}]'

"$dojjo" "$switch_home"
assert_each_marker_count 0 "dojjo generation left a Worktrunk marker behind"
assert_user_hooks "dojjo generation removed a hook Nix did not own"
assert_json '
  (.hooks | has("PermissionRequest") | not)
  and (.hooks | has("Stop") | not)
  and ([.hooks.UserPromptSubmit[] | select(.matcher == "")] | length) == 1
  and [.hooks.SessionEnd[] | .hooks[] | .command] == ["$HOME/.claude/hooks/worktrunk-marker.sh clear --keep"]
' "$switch_settings" "stale marker cleanup left empty groups or removed a user variant"
cmp -s "$work/approvals.before-switch" "$approvals" \
  || fail "backend switch changed Worktrunk approvals"
cp "$switch_settings" "$work/dojjo.before-repeat"
"$dojjo" "$switch_home"
cmp -s "$work/dojjo.before-repeat" "$switch_settings" \
  || fail "repeated dojjo activation rewrote settings"

# The additive policy treats any hook on the marker path as present, so the
# user's variant is dropped before rollback to observe the restored marker.
jq_in_place "$switch_settings" 'del(.hooks.SessionEnd)'
"$worktrunk" "$switch_home"
assert_each_marker_count 1 "rollback to Worktrunk did not restore each marker exactly once"
assert_user_hooks "rollback to Worktrunk removed a user hook"
cp "$switch_settings" "$work/worktrunk.before-repeat"
"$worktrunk" "$switch_home"
cmp -s "$work/worktrunk.before-repeat" "$switch_settings" \
  || fail "repeated Worktrunk activation rewrote settings"
cmp -s "$work/approvals.before-switch" "$approvals" \
  || fail "rollback changed Worktrunk approvals"

# Nix removes or moves only the exact hooks its state says it added.
owned_home="$work/owned-hooks-home"
owned_settings=$(settings_in "$owned_home")
owned_state=$(state_in "$owned_home")
mkdir -p "$owned_home/.claude"
cat > "$owned_settings" <<'JSON'
{
  "hooks": {
    "PreToolUse": [
      {"matcher":null,"hooks":[{"type":"command","command":"$HOME/.third-party/event-hook.sh PreToolUse"}]}
    ],
    "PostToolUse": [
      {"matcher":"Edit","hooks":[{"type":"command","command":"$HOME/.third-party/lint.sh"}]},
      {"matcher":"Glob","hooks":[{"type":"command","command":"$HOME/.claude/hooks/retired.sh --mine"}]}
    ]
  }
}
JSON
"$hooks_old" "$owned_home"
assert_json '
  any(.hooks.PreToolUse[]; .matcher == "Read" and any(.hooks[]; .command == "$HOME/.claude/hooks/retired.sh"))
  and any(.hooks.PostToolUse[]; .matcher == "Edit" and any(.hooks[]; .command == "$HOME/.claude/hooks/moved.sh"))
' "$owned_settings" "owned hooks were not added"
assert_json '
  .version == 2
  and any(.hooks[]; .event == "PreToolUse" and .matcher == "Read" and .command == "$HOME/.claude/hooks/retired.sh")
  and any(.hooks[]; .event == "PostToolUse" and .matcher == "Edit" and .command == "$HOME/.claude/hooks/moved.sh")
  and ([.hooks[] | select(.command | startswith("$HOME/.third-party/"))] | length) == 0
' "$owned_state" "ownership state did not record the exact hooks Nix added"

"$hooks_new" "$owned_home"
assert_json '
  ([.hooks.PreToolUse[] | .hooks[] | select(.command == "$HOME/.claude/hooks/retired.sh")] | length) == 0
  and any(.hooks.PostToolUse[]; .matcher == "Glob" and any(.hooks[]; .command == "$HOME/.claude/hooks/retired.sh --mine"))
  and any(.hooks.PreToolUse[]; .matcher == null and any(.hooks[]; .command == "$HOME/.third-party/event-hook.sh PreToolUse"))
  and ([.hooks.PostToolUse[] | .hooks[] | select(.command == "$HOME/.claude/hooks/moved.sh")] | length) == 1
  and any(.hooks.PostToolUse[]; .matcher == "Edit|Write" and any(.hooks[]; .command == "$HOME/.claude/hooks/moved.sh"))
  and any(.hooks.PostToolUse[]; .matcher == "Edit" and any(.hooks[]; .command == "$HOME/.third-party/lint.sh"))
' "$owned_settings" "a retired or changed owned hook did not reconcile, or a hook Nix never owned changed"
assert_json '
  ([.hooks[] | select(.command == "$HOME/.claude/hooks/retired.sh")] | length) == 0
  and any(.hooks[]; .event == "PostToolUse" and .matcher == "Edit|Write" and .command == "$HOME/.claude/hooks/moved.sh")
' "$owned_state" "ownership state kept a retired hook or missed a changed one"
cp "$owned_settings" "$work/owned.before-repeat"
cp "$owned_state" "$work/owned-state.before-repeat"
"$hooks_new" "$owned_home"
cmp -s "$work/owned.before-repeat" "$owned_settings" \
  || fail "repeated owned-hook activation rewrote settings"
cmp -s "$work/owned-state.before-repeat" "$owned_state" \
  || fail "repeated owned-hook activation rewrote state"

"$hooks_async" "$owned_home"
assert_json '
  [.hooks.PostToolUse[] | select(.matcher == "Bash") | .hooks[] | select(.command == "$HOME/.claude/hooks/record.sh")]
  == [{"type":"command","command":"$HOME/.claude/hooks/record.sh","async":true}]
  and ([.hooks.PreToolUse[] | .hooks[] | select(has("async"))] | length) == 0
' "$owned_settings" "an owned hook declared async was not written once with async: true"
assert_json '
  any(.hooks[]; .command == "$HOME/.claude/hooks/record.sh" and .async == true)
' "$owned_state" "ownership state did not record the async hook"

async_home="$work/async-hooks-home"
"$hooks_async" "$async_home"
assert_json '
  [.hooks.PostToolUse[] | .hooks[] | select(.command == "$HOME/.claude/hooks/record.sh") | .async] == [true]
' "$(settings_in "$async_home")" "a fresh settings.json did not get the async hook"

"$hooks_direct" "$owned_home"
assert_json "
  [.hooks.PostToolUse[] | select(.matcher == \"Bash\") | .hooks[] | select(.args)]
  == [{type:\"command\",command:\"$owned_home/.claude/hooks/record.sh\",args:[\"--flag\"],async:true}]
  and [.hooks.PostToolUse[] | select(.matcher == \"Edit|Write\") | .hooks[]]
  == [{type:\"command\",command:\"$owned_home/.claude/hooks/moved.sh\",args:[]}]
" "$owned_settings" "a hook with args did not replace its shell form with an absolute path"
assert_json "
  any(.hooks[]; .command == \"$owned_home/.claude/hooks/record.sh\" and .args == [\"--flag\"] and .async == true)
  and any(.hooks[]; .command == \"$owned_home/.claude/hooks/moved.sh\" and .args == [])
" "$owned_state" "ownership state did not record hook args"
assert_json '
  [.hooks[][] | .hooks[] | select(.command | contains("/history ") or contains("/quiet.sh "))] | sort_by(.command)
  == [{"type":"command","command":"$HOME/.claude/hooks/quiet.sh 2>/dev/null"},
      {"type":"command","command":"/opt/bin/history hook claude-code","async":true}]
' "$owned_settings" "a program outside HOME or a command that needs a shell lost its shell"
cp "$owned_settings" "$work/direct.before-repeat"
cp "$owned_state" "$work/direct-state.before-repeat"
"$hooks_direct" "$owned_home"
cmp -s "$work/direct.before-repeat" "$owned_settings" \
  || fail "repeated activation rewrote a hook with args"
cmp -s "$work/direct-state.before-repeat" "$owned_state" \
  || fail "repeated activation rewrote the state of a hook with args"
"$hooks_new" "$owned_home"
assert_json '
  [.hooks.PostToolUse[] | .hooks[] | select(.command | endswith("/record.sh") or endswith("/moved.sh"))]
  == [{"type":"command","command":"$HOME/.claude/hooks/moved.sh"},{"type":"command","command":"$HOME/.claude/hooks/record.sh"}]
' "$owned_settings" "rollback did not restore the shell form of a hook with args"

variant_home="$work/direct-variant-home"
mkdir -p "$variant_home/.claude"
cat > "$(settings_in "$variant_home")" <<'JSON'
{"hooks":{"PostToolUse":[{"matcher":"Write","hooks":[{"type":"command","command":"$HOME/.claude/hooks/record.sh --mine"}]}]}}
JSON
"$hooks_direct" "$variant_home"
assert_json '
  [.hooks.PostToolUse[] | .hooks[] | .command | select(contains("/record.sh"))] == ["$HOME/.claude/hooks/record.sh --mine"]
' "$(settings_in "$variant_home")" "a user hook on the same path did not suppress the hook with args"

absolute_home="$work/direct-absolute-home"
mkdir -p "$absolute_home/.claude"
cat > "$(settings_in "$absolute_home")" <<JSON
{"hooks":{"PostToolUse":[{"matcher":"Write","hooks":[{"type":"command","command":"$absolute_home/.claude/hooks/record.sh --mine"}]}]}}
JSON
"$hooks_direct" "$absolute_home"
assert_json '
  [.hooks.PostToolUse[] | select(any(.hooks[]; .command | contains("/record.sh"))) | .matcher] == ["Write", "Bash"]
' "$(settings_in "$absolute_home")" "a user hook spelled with the absolute path removed the hook with args"

spaced_direct_home="$work/direct home with spaces"
"$hooks_direct" "$spaced_direct_home"
assert_json "
  [.hooks.PostToolUse[] | .hooks[] | select(.args) | .command]
  == [\"$spaced_direct_home/.claude/hooks/moved.sh\", \"$spaced_direct_home/.claude/hooks/record.sh\"]
" "$(settings_in "$spaced_direct_home")" "a home with spaces lost a hook with args"

printf 'PASS unit-claude-settings-ownership\n'
