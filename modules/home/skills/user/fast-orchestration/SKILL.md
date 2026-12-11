---
name: fast-orchestration
description: "Speed up sub-agent waves with parallel DAGs, pre-packed briefs, and coverage gates."
---

# Fast orchestration

Choose the lowest-overhead execution tier that solves the task. Keep coordination deterministic and bounded.

## Tier 0. Deterministic DAG (`swarm-run dag`)

1. Run bulk checks, builds, and transforms without LLM turns for 50x to 100x speedup.
2. Write a task spec JSON with `id`, `deps`, `cmd`, `verify_cmd`, `output_file`, and `required_artifacts`.
3. Enforce `required_artifacts` and `verify_cmd` on every task so empty outputs fail fast.
4. Pass `--resume <state.json>` to skip cached passing tasks and re-run failed shards only.

```bash
swarm-run dag spec.json --concurrency 16 --resume state.json --out-dir /tmp/dag-logs
```

## Tier 1. Wave-parallel subagents

1. Run one orchestrator recon pass to map dependencies and exact `file:line` spans.
2. Partition work into a DAG of disjoint file sets.
3. Dispatch every ready wave in one turn with `run_in_background`. Never serialize independent workers.
4. Pre-pack each worker brief with exact fields.
   - Goal and constraints
   - Exact `file:line` spans and shared types
   - Owned paths and checkout path
   - Verify command and compact return shape
5. Instruct workers to batch independent tool calls per turn and write large details to disk.
6. Land finished JJ workspaces in one call with batch `agent-checkout land`.

```bash
agent-checkout land NAME1 NAME2 NAME3
```

## Tier 2. Completeness and quality gate

1. Record an explicit slice manifest before dispatch so zero subtasks drop silently.
2. Validate structured shard outputs against `required_fields` with `swarm-run fanout`.
3. Pass `--resume` for shard-only retry on failed or malformed shards.
4. Run post-land integrated verification on the combined diff before reporting.
5. Measure orchestration health with `orchestration-census.py` (`--since YYYY-MM-DD`).

```bash
swarm-run fanout manifest.json --concurrency 16 --max-retries 1 --resume fanout-state.json
uv run modules/home/claude/evals/orchestration-census.py --since 2026-12-01
```
