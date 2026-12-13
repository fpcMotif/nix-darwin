---
name: fast-orchestration
description: "Speed up sub-agent waves with parallel DAGs, pre-packed briefs, and coverage gates."
---

# Fast orchestration

Choose the lowest-overhead execution tier that solves the task. Keep coordination deterministic and bounded with zero temp files.

## Tier 0. Deterministic execution (`swarm-run cmd` and `swarm-run dag -`)

1. Run bulk checks, builds, and transforms without LLM turns via `swarm-run cmd` or `swarm-run dag -`.
2. Use `swarm-run cmd --named` for parallel ad-hoc commands without writing JSON.
3. Pipe DAG or fanout JSON on stdin (`-`) or pass `--spec '<json>'` instead of creating scratch files.
4. Enforce `required_artifacts` and `verify_cmd` on every task so empty outputs fail fast; pass `--resume <state.json>` to skip cached passing shards.

```bash
swarm-run cmd --named check="hk check --all" build="nix flake check"
swarm-run dag - --concurrency 16 --resume state.json <<'JSON'
{"tasks":[{"id":"a","cmd":"echo ok","verify_cmd":"true"}]}
JSON
```

## Tier 1. Recon, workspace batching, and wave-parallel subagents

1. Run `swarm-run recon DIR --files ...` once to map symbols, exports, line counts, and exact `file:line` spans before writing briefs.
2. Partition work into a DAG of disjoint file sets and create parallel JJ workspaces in one call with `agent-checkout create-many`.
3. Dispatch every ready wave in one turn with async background subagents. Never serialize independent workers.
4. Pre-pack each worker brief with exact fields:
   - Goal and constraints
   - Exact `file:line` spans and shared types
   - Owned paths and checkout path
   - Verify command and compact return shape
5. Instruct workers to batch independent tool calls per turn and write large details to disk.
6. Land finished JJ workspaces in one call with `agent-checkout land`.

```bash
swarm-run recon . --files src/a.ts src/b.ts
agent-checkout create-many w1 w2 w3
agent-checkout land w1 w2 w3
```

## Tier 2. Completeness and disjointness gate (`swarm-run gate -`)

1. Record an explicit slice manifest before dispatch so zero subtasks drop silently.
2. Validate structured shard outputs via `swarm-run fanout -` / `--spec` with `required_fields` and `--resume` for shard-only retries.
3. Pipe expected slices and worker ownership/outputs to `swarm-run gate -` (stdin) to verify 100% slice coverage and disjointness before landing.
4. Run post-land integrated verification on the combined diff before reporting.
5. Measure orchestration health with `orchestration-census.py` (`--since YYYY-MM-DD`).

```bash
swarm-run fanout - --concurrency 16 --max-retries 1 --resume fanout-state.json <<'JSON'
{"cmd_template":"...","shards":[]}
JSON
swarm-run gate - <<'JSON'
{"expected":["s1","s2"],"actual":[]}
JSON
uv run modules/home/claude/evals/orchestration-census.py --since 2026-12-01
```
