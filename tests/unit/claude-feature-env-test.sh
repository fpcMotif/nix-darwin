#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  echo "usage: claude-feature-env-test.sh ZSH_INIT_FILE" >&2
  exit 2
fi
init_file=$1

work=$(mktemp -d "${TMPDIR:-/tmp}/claude-feature-env.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
work=$(cd "$work" && pwd -P)

awk '/_unset_ai_env\(\)/,/^[[:space:]]*cc-artifact\(\)/' "$init_file" > "$work/claude-fns.zsh"
if ! grep -q '_claude_feature_env()' "$work/claude-fns.zsh" || ! grep -q 'cc-artifact()' "$work/claude-fns.zsh"; then
  printf 'FAIL: failed to extract claude wrapper functions from %s\n' "$init_file" >&2
  exit 1
fi

export HOME="$work/home"
mkdir -p "$HOME/.local/bin" "$HOME/.claude"
cat > "$HOME/.local/bin/claude" <<'EOF'
#!/usr/bin/env bash
printf 'ARTIFACT=%s WORKFLOWS=%s BUNDLED=%s ARGS=%s\n' \
  "${CLAUDE_CODE_DISABLE_ARTIFACT-<unset>}" \
  "${CLAUDE_CODE_DISABLE_WORKFLOWS-<unset>}" \
  "${CLAUDE_CODE_DISABLE_BUNDLED_SKILLS-<unset>}" \
  "$*"
EOF
chmod +x "$HOME/.local/bin/claude"

unset CLAUDE_CODE_DISABLE_ARTIFACT CLAUDE_CODE_DISABLE_WORKFLOWS CLAUDE_CODE_DISABLE_BUNDLED_SKILLS

run_case() {
  local label=$1 dir=$2 cmd=$3 expected=$4
  local got
  got=$(cd "$dir" && zsh -fc "source '$work/claude-fns.zsh'; $cmd")
  if [ "$got" != "$expected" ]; then
    printf 'FAIL [%s]: expected %s, got %s\n' "$label" "$expected" "$got" >&2
    exit 1
  fi
}

mkdir -p "$work/plain"
run_case "plain claude" "$work/plain" "claude --version" "ARTIFACT=1 WORKFLOWS=1 BUNDLED=1 ARGS=--version"
run_case "plain cc" "$work/plain" "cc --version" "ARTIFACT=1 WORKFLOWS=1 BUNDLED=1 ARGS=--dangerously-skip-permissions --version"

mkdir -p "$work/proj-art/.claude" "$work/proj-art/a/b"
printf '{"enableArtifact":true}\n' > "$work/proj-art/.claude/settings.json"
run_case "project enableArtifact" "$work/proj-art" "claude" "ARTIFACT=<unset> WORKFLOWS=1 BUNDLED=1 ARGS="
run_case "project enableArtifact cc" "$work/proj-art" "cc" "ARTIFACT=<unset> WORKFLOWS=1 BUNDLED=1 ARGS=--dangerously-skip-permissions"
run_case "nested enableArtifact" "$work/proj-art/a/b" "claude" "ARTIFACT=<unset> WORKFLOWS=1 BUNDLED=1 ARGS="

printf '{"enableArtifact":false}\n' > "$work/proj-art/.claude/settings.local.json"
run_case "local overrides project" "$work/proj-art" "claude" "ARTIFACT=1 WORKFLOWS=1 BUNDLED=1 ARGS="

run_case "plain claude-artifact" "$work/plain" "claude-artifact -p hi" "ARTIFACT=0 WORKFLOWS=1 BUNDLED=1 ARGS=-p hi"
run_case "plain cc-artifact" "$work/plain" "cc-artifact -p hi" "ARTIFACT=0 WORKFLOWS=1 BUNDLED=1 ARGS=--dangerously-skip-permissions -p hi"

rm -f "$work/proj-art/.claude/settings.local.json"
run_case "explicit env wins over project" "$work/proj-art" "CLAUDE_CODE_DISABLE_ARTIFACT=1 claude" "ARTIFACT=1 WORKFLOWS=1 BUNDLED=1 ARGS="

mkdir -p "$work/proj-wf/.claude"
printf '{}\n' > "$work/proj-wf/.claude/settings.local.json"
printf '{"enableWorkflows":true,"disableBundledSkills":false}\n' > "$work/proj-wf/.claude/settings.json"
run_case "workflows and bundled opt-in" "$work/proj-wf" "claude" "ARTIFACT=1 WORKFLOWS=<unset> BUNDLED=<unset> ARGS="

printf '{"enableArtifact":true}\n' > "$HOME/.claude/settings.json"
run_case "home ignored as project" "$HOME" "claude" "ARTIFACT=1 WORKFLOWS=1 BUNDLED=1 ARGS="

printf 'PASS unit-claude-feature-env\n'
