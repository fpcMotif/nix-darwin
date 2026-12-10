#!/usr/bin/env bash
# The Nix sandbox cannot see the live picker dirs, ~/.claude settings, or plugin cache, so
# tests/unit/skill-hygiene-test.nix cannot prove what activation applied
# (docs/adr/0004-macos-settings-testing-strategy.md).
set -uo pipefail

pass=0
fail=0
skip=0

green() { printf '\033[32m%s\033[0m' "$1"; }
red() { printf '\033[31m%s\033[0m' "$1"; }
yellow() { printf '\033[33m%s\033[0m' "$1"; }

ok() {
  printf '  %s %s\n' "$(green PASS)" "$1"
  pass=$((pass + 1))
}
bad() {
  printf '  %s %s\n' "$(red FAIL)" "$1"
  fail=$((fail + 1))
}
na() {
  printf '  %s %s\n' "$(yellow SKIP)" "$1"
  skip=$((skip + 1))
}

section() { printf '\n\033[1m%s\033[0m\n' "$1"; }

require_tool_or_exit() {
  command -v "$1" >/dev/null 2>&1 || {
    printf 'verify-agent-skills: missing required tool: %s\n' "$1" >&2
    exit 2
  }
}
require_tool_or_exit jq

# The live manifest only exists after a switch. AGENT_SKILLS_MANIFEST lets a
# `nix build ...home.file."<path>".source` output be checked before one.
MANIFEST="${AGENT_SKILLS_MANIFEST:-${HOME}/.config/agent-skills/manifest.json}"
CLAUDE_SKILLS="${HOME}/.claude/skills"
AGENTS_SKILLS="${HOME}/.agents/skills"
SETTINGS="${HOME}/.claude/settings.json"
LOCAL_SETTINGS="${HOME}/.claude/settings.local.json"

if [ ! -f "$MANIFEST" ]; then
  printf 'verify-agent-skills: missing %s -- run `just switch` first\n' "$MANIFEST" >&2
  exit 2
fi

manifest_query() { jq -r "$1" "$MANIFEST"; }

# The cache keys each install as <marketplace>/<plugin>, the reverse of the <plugin>@<marketplace> id.
PLUGIN_ID=$(manifest_query '.pluginId')
PLUGIN_CACHE="${HOME}/.claude/plugins/cache/${PLUGIN_ID#*@}/${PLUGIN_ID%@*}"
PSTACK_PLUGIN_ID=$(manifest_query '.pstackPluginId // empty')

# Not `mapfile`: it is a bash-4 builtin and macOS /bin/bash is 3.2, so the
# system bash would produce empty lists and pass everything.
CLAUDE_HIDDEN=(); PLUGIN_PROVIDED=(); PLUGIN_OMITTED=(); PSTACK_PROVIDED=(); EXCLUDED=()
LOCAL_SKILLS=(); DENIED=(); TARGET_DIRS=()
while IFS= read -r item; do [ -n "$item" ] && CLAUDE_HIDDEN+=("$item"); done < <(manifest_query '.claudeHidden[]')
while IFS= read -r item; do [ -n "$item" ] && PLUGIN_PROVIDED+=("$item"); done < <(manifest_query '.pluginProvided[]')
while IFS= read -r item; do [ -n "$item" ] && PLUGIN_OMITTED+=("$item"); done < <(manifest_query '.pluginOmitted[]? // empty')
while IFS= read -r item; do [ -n "$item" ] && PSTACK_PROVIDED+=("$item"); done < <(manifest_query '.pstackProvided[]? // empty')
while IFS= read -r item; do [ -n "$item" ] && EXCLUDED+=("$item"); done < <(manifest_query '.excluded[]')
while IFS= read -r item; do [ -n "$item" ] && LOCAL_SKILLS+=("$item"); done < <(manifest_query '.localSkills[]')
while IFS= read -r item; do [ -n "$item" ] && DENIED+=("$item"); done < <(manifest_query '.deniedPluginSkills[]')
while IFS= read -r item; do [ -n "$item" ] && TARGET_DIRS+=("$item"); done < <(manifest_query '.targetDirs[]')

# Claude Code reads settings.local.json over settings.json. The /skills TUI
# writes to the local file, so a UI toggle can silently override the managed
# value.
effective_override() {
  local id="$1" override=""
  if [ -f "$LOCAL_SETTINGS" ]; then
    override=$(jq -r --arg k "$id" '.skillOverrides[$k] // empty' "$LOCAL_SETTINGS" 2>/dev/null)
  fi
  if [ -z "$override" ] && [ -f "$SETTINGS" ]; then
    override=$(jq -r --arg k "$id" '.skillOverrides[$k] // empty' "$SETTINGS" 2>/dev/null)
  fi
  printf '%s' "${override:-on}"
}

section "1. Claude-visible duplicates (bundle copy must be hidden)"
# Bash before 4.4 treats an empty array as unset under `set -u`, hence the
# `${a[@]+...}` guard on every array expansion.
for id in ${CLAUDE_HIDDEN[@]+"${CLAUDE_HIDDEN[@]}"}; do
  got=$(effective_override "$id")
  if [ "$got" = "off" ]; then
    ok "$id hidden from Claude (skillOverrides=off)"
  else
    bad "$id has skillOverrides='$got', expected 'off' -- it is listed twice (bundle + plugin)"
  fi
done
omitted_leaks=0
for id in ${PLUGIN_OMITTED[@]+"${PLUGIN_OMITTED[@]}"}; do
  if [ -e "$CLAUDE_SKILLS/$id" ] || [ -L "$CLAUDE_SKILLS/$id" ]; then
    bad "$id still linked in $CLAUDE_SKILLS while its Claude plugin is enabled"
    omitted_leaks=$((omitted_leaks + 1))
  fi
done
[ "$omitted_leaks" -eq 0 ] && ok "all ${#PLUGIN_OMITTED[@]} plugin-served skills omitted from ~/.claude/skills"

section "2. Hidden ids are actually replaced by the plugin"
# The failure mode of deriving the hidden set from the flake pin: if the pin
# runs AHEAD of the plugin, an id gets hidden with nothing to replace it.
plugin_enabled=0
if jq -e --arg id "$PLUGIN_ID" '.enabledPlugins[$id] == true' "$SETTINGS" >/dev/null 2>&1; then
  plugin_enabled=1
  ok "$PLUGIN_ID enabled in $SETTINGS"
else
  fallback_missing=0
  for id in ${PLUGIN_PROVIDED[@]+"${PLUGIN_PROVIDED[@]}"}; do
    if [ ! -e "$CLAUDE_SKILLS/$id/SKILL.md" ]; then
      bad "$PLUGIN_ID disabled and fallback $id missing from $CLAUDE_SKILLS"
      fallback_missing=$((fallback_missing + 1))
    fi
  done
  [ "$fallback_missing" -eq 0 ] && ok "$PLUGIN_ID disabled; all ${#PLUGIN_PROVIDED[@]} Nix fallback skills present in $CLAUDE_SKILLS"
fi
if [ "$plugin_enabled" -eq 1 ] && [ -d "$PLUGIN_CACHE" ]; then
  declared=$(find "$PLUGIN_CACHE" -maxdepth 3 -name plugin.json -path '*/.claude-plugin/*' \
    -exec jq -r '.skills[]? | split("/") | last' {} + 2>/dev/null | sort -u)
  for id in ${PLUGIN_PROVIDED[@]+"${PLUGIN_PROVIDED[@]}"}; do
    if printf '%s\n' "$declared" | grep -qx "$id"; then
      ok "$id is declared by the enabled plugin"
    else
      bad "$id is hidden from Claude but the plugin does not declare it -- the flake pin is ahead of the plugin, so this skill is now invisible"
    fi
  done
  # Claude reads the plugin copy, every other agent the bundle copy. Different
  # cadences (plugin release vs flake pin) make drift expected, not a failure.
  drift=0
  for id in ${PLUGIN_PROVIDED[@]+"${PLUGIN_PROVIDED[@]}"}; do
    bundle="$AGENTS_SKILLS/$id/SKILL.md"
    plugin=$(find "$PLUGIN_CACHE" -path "*/skills/*/$id/SKILL.md" -print -quit 2>/dev/null)
    if [ -f "$bundle" ] && [ -n "$plugin" ] && ! cmp -s "$bundle" "$plugin"; then
      drift=$((drift + 1))
    fi
  done
  if [ "$drift" -eq 0 ]; then
    ok "plugin and bundle SKILL.md identical for every hidden id"
  else
    na "$drift hidden ids differ between plugin and bundle text (plugin release vs flake pin); Claude reads the plugin, other agents the bundle"
  fi
elif [ "$plugin_enabled" -eq 1 ]; then
  na "plugin cache not found at $PLUGIN_CACHE"
fi
if [ -n "$PSTACK_PLUGIN_ID" ]; then
  if jq -e --arg id "$PSTACK_PLUGIN_ID" '.enabledPlugins[$id] == true' "$SETTINGS" >/dev/null 2>&1; then
    ok "$PSTACK_PLUGIN_ID enabled in $SETTINGS"
  else
    pstack_missing=0
    for id in ${PSTACK_PROVIDED[@]+"${PSTACK_PROVIDED[@]}"}; do
      if [ ! -e "$CLAUDE_SKILLS/$id/SKILL.md" ]; then
        bad "$PSTACK_PLUGIN_ID disabled and fallback $id missing from $CLAUDE_SKILLS"
        pstack_missing=$((pstack_missing + 1))
      fi
    done
    [ "$pstack_missing" -eq 0 ] && ok "$PSTACK_PLUGIN_ID disabled; all ${#PSTACK_PROVIDED[@]} Nix fallback skills present in $CLAUDE_SKILLS"
  fi
fi

section "3. Refused ids are gone from the plugin manifest"
# skillOverrides cannot touch a plugin skill, so these are pruned out of the
# cached manifest instead. A plugin update restores them until the next switch.
if [ -d "$PLUGIN_CACHE" ]; then
  for id in ${DENIED[@]+"${DENIED[@]}"}; do
    if find "$PLUGIN_CACHE" -maxdepth 3 -name plugin.json -path '*/.claude-plugin/*' \
      -exec jq -e --arg id "$id" \
      'any(.skills[]?; split("/") | last == $id)' {} + >/dev/null 2>&1; then
      bad "$id is still declared in a cached plugin manifest -- re-run \`just switch\` (a plugin update restores it)"
    else
      ok "$id pruned from the plugin manifest"
    fi
  done
else
  na "plugin cache not found at $PLUGIN_CACHE"
fi

section "4. Deny rules present (covers the post-update window)"
if [ -f "$SETTINGS" ]; then
  for id in ${DENIED[@]+"${DENIED[@]}"}; do
    if jq -e --arg r "Skill(mattpocock-skills:${id})" \
      'any(.permissions.deny[]?; . == $r)' "$SETTINGS" >/dev/null 2>&1; then
      ok "Skill(mattpocock-skills:$id) denied"
    else
      bad "missing deny rule Skill(mattpocock-skills:$id) in $SETTINGS"
    fi
  done
else
  na "$SETTINGS not found"
fi

section "5. Other agents keep the full bundle (the hard constraint)"
# Codex, Droid, OpenCode and Crush have no plugin system, so the bundle is their only copy.
if [ -d "$AGENTS_SKILLS" ]; then
  missing=0
  for id in ${PLUGIN_PROVIDED[@]+"${PLUGIN_PROVIDED[@]}"} ${PSTACK_PROVIDED[@]+"${PSTACK_PROVIDED[@]}"}; do
    if [ ! -e "$AGENTS_SKILLS/$id/SKILL.md" ]; then
      bad "$id hidden from Claude but ALSO absent from $AGENTS_SKILLS -- Codex/Droid lost it"
      missing=$((missing + 1))
    fi
  done
  [ "$missing" -eq 0 ] && ok "all $(( ${#PLUGIN_PROVIDED[@]} + ${#PSTACK_PROVIDED[@]} )) plugin-duplicated skills still present in ~/.agents/skills"
else
  na "$AGENTS_SKILLS not found"
fi

section "6. Vendored skills survive on every surface"
for id in ${LOCAL_SKILLS[@]+"${LOCAL_SKILLS[@]}"}; do
  got=$(effective_override "$id")
  if [ "$got" != "on" ]; then
    bad "vendored skill $id has skillOverrides='$got' -- it has no plugin copy, so it is now unreachable in Claude"
  elif [ -e "$CLAUDE_SKILLS/$id/SKILL.md" ]; then
    ok "$id present and visible"
  else
    bad "vendored skill $id missing from $CLAUDE_SKILLS"
  fi
done

section "7. Excluded ids absent from every picker dir"
for dir in ${TARGET_DIRS[@]+"${TARGET_DIRS[@]}"}; do
  [ -d "${HOME}/${dir}" ] || continue
  for id in ${EXCLUDED[@]+"${EXCLUDED[@]}"}; do
    if [ -e "${HOME}/${dir}/${id}" ]; then
      bad "excluded skill '$id' reappeared in ~/${dir} (the external \`skills\` CLI re-installs some of these)"
    fi
  done
done
ok "excluded-id sweep completed over ${#TARGET_DIRS[@]} picker dirs"

section "8. No dangling skill symlinks"
for dir in ${TARGET_DIRS[@]+"${TARGET_DIRS[@]}"}; do
  [ -d "${HOME}/${dir}" ] || continue
  while IFS= read -r link; do
    [ -n "$link" ] || continue
    bad "dangling symlink ~/${dir}/$(basename "$link") -> $(readlink "$link")"
  done < <(find "${HOME}/${dir}" -maxdepth 1 -type l ! -exec test -e {} \; -print 2>/dev/null)
done
ok "dangling-symlink sweep completed"

section "9. Global CLAUDE.md hygiene (real tools only, dead tools removed)"
CLAUDE_MD="${HOME}/.claude/CLAUDE.md"
CLAUDE_DEV="${HOME}/.claude/guidance/development.md"
if [ -f "$CLAUDE_MD" ]; then
  claude_md_content=$(cat "$CLAUDE_MD" "$CLAUDE_DEV" 2>/dev/null || cat "$CLAUDE_MD")
  mentions() { printf '%s\n' "$claude_md_content" | grep -q "$@"; }

  banned_found=0
  for term in gemini deepwiki mgrep lazygit deep-research chezmoi; do
    if mentions -i "$term"; then
      bad "banned term '$term' found in $CLAUDE_MD"
      banned_found=1
    fi
  done
  [ "$banned_found" -eq 0 ] && ok "no dead/banned tools found in $CLAUDE_MD"

  tools_missing=0
  for tool in fd rg bat eza dust procs btm ax delta hyperfine fff; do
    if ! mentions "\b$tool\b"; then
      bad "required tool '$tool' not mentioned in $CLAUDE_MD"
      tools_missing=1
    fi
  done
  if ! mentions "ast-grep" && ! mentions "\bsg\b"; then
    bad "ast-grep/sg not mentioned in $CLAUDE_MD"
    tools_missing=1
  fi
  [ "$tools_missing" -eq 0 ] && ok "all required modern tools present in $CLAUDE_MD"
else
  na "$CLAUDE_MD does not exist"
fi

section "10. Skill references resolve to a skill the model can call"
# A skill body that names a skill Claude cannot reach sends the agent nowhere.
# `/x` and **x** are user-facing, so a user-only (disable-model-invocation) target
# is fine there; Skill tool with "x" is the model's own call and needs a callable x.
# Bold refs are checked only when x is a known skill name, since bold is also prose.
INSTALLED="${HOME}/.claude/plugins/installed_plugins.json"
# Built-in Claude Code commands, plus `/x` tokens that are paths or API endpoints.
NOT_SKILLS="build clear code-simplify compact config debug deslop help init loop mcp model permissions plan review security-review settings ship simplify spec test visualize run schedule tmp comments files reviews proc sys fork resume tree command fleet hooks pstack-agents verify"
if [ -f "$INSTALLED" ] && [ -f "$SETTINGS" ] && command -v rg >/dev/null 2>&1; then
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
  override_files=("$SETTINGS")
  [ -f "$LOCAL_SETTINGS" ] && override_files+=("$LOCAL_SETTINGS")
  jq -r '.skillOverrides // {} | to_entries[] | select(.value == "off") | .key' \
    "${override_files[@]}" 2>/dev/null | sort -u >"$work/off"
  jq -r '.permissions.deny[]? | select(startswith("Skill(")) | ltrimstr("Skill(") | rtrimstr(")")' \
    "$SETTINGS" | sort -u >"$work/denied"
  jq -r '.enabledPlugins // {} | to_entries[] | select(.value == true) | .key' "$SETTINGS" >"$work/enabled"

  model_status() {
    if rg -q -m1 '^disable-model-invocation: true' "$1/SKILL.md" 2>/dev/null; then
      printf 'model-off'
    else
      printf 'ok'
    fi
  }

  # idx.tsv: bare name, qualified name, status, skill dir.
  : >"$work/idx.tsv"
  for d in "$CLAUDE_SKILLS"/*/; do
    d=${d%/}; id=$(basename "$d")
    [ -f "$d/SKILL.md" ] || continue
    if grep -qx "$id" "$work/off"; then st=off; else st=$(model_status "$d"); fi
    printf '%s\t%s\t%s\t%s\n' "$id" "$id" "$st" "$d" >>"$work/idx.tsv"
  done
  while IFS=$'\t' read -r key path; do
    [ -d "$path" ] || continue
    plugin=${key%@*}
    grep -qx "$key" "$work/enabled" && penabled=1 || penabled=0
    manifest="$path/.claude-plugin/plugin.json"
    if [ -f "$manifest" ] && jq -e '.skills | type == "array"' "$manifest" >/dev/null 2>&1; then
      dirs=$(jq -r '.skills[]' "$manifest" | while IFS= read -r s; do printf '%s\n' "$path/${s#./}"; done)
    else
      dirs=$(find "$path/skills" -mindepth 1 -maxdepth 1 -type d 2>/dev/null)
    fi
    disabled=$(find "$path/skills-disabled" -mindepth 1 -maxdepth 1 -type d 2>/dev/null)
    for d in $dirs; do
      d=${d%/}; id=$(basename "$d")
      [ -f "$d/SKILL.md" ] || continue
      if [ "$penabled" -eq 0 ]; then st="plugin-off"
      elif grep -qx "$plugin:$id" "$work/denied"; then st=denied
      else st=$(model_status "$d"); fi
      printf '%s\t%s:%s\t%s\t%s\n' "$id" "$plugin" "$id" "$st" "$d" >>"$work/idx.tsv"
    done
    for d in $disabled; do
      id=$(basename "$d")
      printf '%s\t%s:%s\t%s\t%s\n' "$id" "$plugin" "$id" disabled "$d" >>"$work/idx.tsv"
    done
  done < <(jq -r '.plugins | to_entries[] | "\(.key)\t\(.value[0].installPath)"' "$INSTALLED")
  # Section 3 prunes denied ids from plugin.json, so they need their own rows.
  awk -F: '{ printf "%s\t%s\tdenied\t-\n", $2, $0 }' "$work/denied" >>"$work/idx.tsv"

  # refs.tsv: referring skill, ref kind, referenced name. Only skills Claude loads are scanned.
  : >"$work/refs.tsv"
  while IFS=$'\t' read -r _ qual st dir; do
    case "$st" in ok|model-off) ;; *) continue ;; esac
    {
      rg -L -o --no-filename -g '*.md' -g '!**/references/*-tools.md' '`/([a-z][a-z0-9:-]+)`' --replace 'slash	$1' "$dir"
      rg -L -o --no-filename -g '*.md' -g '!**/references/*-tools.md' 'Skill tool with "([a-z][a-z0-9:-]+)"' --replace 'tool	$1' "$dir"
      rg -L -o --no-filename -g '*.md' -g '!**/references/*-tools.md' '\*\*([a-z]+-[a-z0-9-]+)\*\*' --replace 'bold	$1' "$dir"
    } 2>/dev/null | sort -u | while IFS= read -r ref; do printf '%s\t%s\n' "$qual" "$ref"; done >>"$work/refs.tsv"
  done <"$work/idx.tsv"

  broken=$(awk -F'\t' -v notskills="$NOT_SKILLS" '
    BEGIN { n = split(notskills, b, " "); for (i = 1; i <= n; i++) notskill[b[i]] = 1 }
    FNR == NR {
      known[$1] = 1; known[$2] = 1
      if ($3 == "ok") { callable[$1] = 1; callable[$2] = 1 }
      if ($3 == "ok" || $3 == "model-off") { reachable[$1] = 1; reachable[$2] = 1 }
      if (!($1 in why) || why[$1] != "ok") why[$1] = $3
      why[$2] = $3
      next
    }
    {
      name = $3; self = $1; sub(/^.*:/, "", self)
      if (name == $1 || name == self || name in notskill) next
      if ($2 == "tool" && name in callable) next
      if ($2 != "tool" && name in reachable) next
      if ($2 == "bold" && name ~ /^principle-/ && ("pstack-principles" in callable)) next
      if (self == "poteto-mode" && $2 != "tool" && (name == "no-comments" || name == "unslop" || name == "technical-writing" || name == "setup-pstack")) next
      if ($2 == "bold" && !(name in known)) next
      reason = (name in why) ? why[name] : "missing"
      line = $1 ": " name " (" reason ")"
      if (!(line in seen)) { seen[line] = 1; print line }
    }' "$work/idx.tsv" "$work/refs.tsv" | sort)

  if [ -z "$broken" ]; then
    ok "every skill reference in $(cut -f2 "$work/idx.tsv" | wc -l | tr -d ' ') indexed skills resolves to a callable skill"
  else
    while IFS= read -r line; do bad "$line"; done <<<"$broken"
  fi

  section "11. Synced Cowork leaks and Claude frontmatter budget"
  if [ -e "${HOME}/.claude/skills/synced" ]; then
    bad "~/.claude/skills/synced still exists and leaks cloud skills into Claude"
  else
    ok "~/.claude/skills/synced absent"
  fi
  synced_leaks=0
  for sm in "${HOME}/.claude/plugins/synced"/*/manifest.json; do
    [ -f "$sm" ] || continue
    if ! jq -e '(.plugins // []) | length == 0' "$sm" >/dev/null 2>&1; then
      bad "synced plugin manifest still active: $sm"
      synced_leaks=$((synced_leaks + 1))
    fi
  done
  [ "$synced_leaks" -eq 0 ] && ok "no active ~/.claude/plugins/synced manifests"

  core_chars=0
  total_chars=0
  while IFS=$'\t' read -r _ qual st dir; do
    [ "$st" = "ok" ] || continue
    [ -f "$dir/SKILL.md" ] || continue
    desc_chars=$(awk '
      NR == 1 && /^---$/ { fm = 1; next }
      fm && /^---$/ { exit }
      fm { n += length($0) + 1 }
      END { print n + 0 }
    ' "$dir/SKILL.md")
    entry_chars=$(( ${#qual} + desc_chars + 4 ))
    total_chars=$(( total_chars + entry_chars ))
    case "$qual" in
      agent-skills:*) ;;
      *) core_chars=$(( core_chars + entry_chars )) ;;
    esac
  done <"$work/idx.tsv"
  if [ "$core_chars" -le 5000 ]; then
    ok "Claude core model-invoked frontmatter within budget (${core_chars} <= 5000 chars)"
  else
    bad "Claude core model-invoked frontmatter ${core_chars} chars exceeds 5000-char budget"
  fi
  if [ "$total_chars" -le 20000 ]; then
    ok "Claude total model-invoked frontmatter (with trial plugins) within budget (${total_chars} <= 20000 chars)"
  else
    bad "Claude total model-invoked frontmatter ${total_chars} chars exceeds 20000-char budget"
  fi
else
  na "needs $INSTALLED, $SETTINGS, and rg"
fi

printf '\n%s: %d passed, %d failed, %d skipped\n' \
  "$(basename "$0")" "$pass" "$fail" "$skip"
[ "$fail" -eq 0 ]
