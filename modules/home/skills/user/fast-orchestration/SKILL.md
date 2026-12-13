---
name: fast-orchestration
description: "Batch checks, sharded DAGs, and subagent waves via swarm-run and agent-checkout."
---

# Fast orchestration

Route each multi-step job to the lowest-overhead parallel runner that matches it. Pipe JSON on stdin (`-`) or pass `--spec '<json>'`.

| Branch | Command | Completion criterion |
| --- | --- | --- |
| Auto-detected repo gates | `swarm-run verify [DIR]` | `completeness_ok && failed == 0` |
| Multi-span or >300-line context pack | `swarm-run spans --dir DIR ...` | `!truncated` or `omitted_hits` accounted for |
| 2-10 independent checks | `swarm-run cmd --named` | `completeness_ok && failed == 0` |
| Dependent build or transform graph | `swarm-run dag -` | `completeness_ok && required_artifacts` |
| Same command across N shards | `swarm-run fanout -` | `completeness_ok && required_fields` |
| Parallel subagent edits | `recon`, `create-many`, wave, `gate`, `land` | `completeness_ok && disjoint_ok` |

## Repo verification and context spans (`swarm-run verify` / `spans`)

Run auto-detected typecheck, lint, boundary, format, or affected Nix checks concurrently with `first_errors` extraction, and pack multiple numbered line ranges or grep windows in one call.

```bash
swarm-run verify . --changed
swarm-run spans --dir . src/a.ts:10:60 src/b.ts --grep "TargetSym"
```

## Parallel checks (`swarm-run cmd`)

Run independent shell checks, builds, and queries in one call.

```bash
swarm-run cmd --named check="hk check --all" test="bun test"
```

## Dependent graphs (`swarm-run dag`)

Run ordered steps with `deps`, `verify_cmd`, and `required_artifacts`. Pass `--resume <state.json>` to skip cached passes on retry.

```bash
swarm-run dag - --concurrency 16 --resume /tmp/dag-state.json <<'JSON'
{"tasks":[
  {"id":"gen","cmd":"bun run codegen","required_artifacts":["dist/schema.json"],"verify_cmd":"test -s dist/schema.json"},
  {"id":"check","deps":["gen"],"cmd":"bun test"}
]}
JSON
```

## Sharded transforms (`swarm-run fanout`)

Run one `cmd_template` across N shards, check `required_fields` in each JSON `output_file`, and retry failed shards with `--resume`.

```bash
swarm-run fanout - --concurrency 16 --max-retries 1 --resume /tmp/fanout-state.json <<'JSON'
{
  "cmd_template":"./process.sh {shard_id} {input_file} {output_file}",
  "required_fields":["shard_id","ok"],
  "shards":[{"shard_id":"s1","input_file":"in/s1.json","output_file":"out/s1.json"}]
}
JSON
```

## Subagent waves (`recon` -> `gate` -> `land`)

1. Run `swarm-run recon DIR --files a,b` once to collect VCS status and `file:line` symbol outlines.
2. Partition edits into disjoint file globs and create JJ workspaces in one call with `agent-checkout create-many`.
3. Dispatch every ready wave in one turn with background subagents; pre-pack goal, exact `file:line` spans, shared types, owned globs, checkout path, `verify_cmd`, and compact verdict shape in each brief.
4. Pipe slice ownership to `swarm-run gate -` until `completeness_ok` and `disjoint_ok` pass; inspect active workspaces with `agent-checkout status --json` if a slice fails.
5. Land passing workspaces in one call with `agent-checkout land`, then run `swarm-run verify . --changed --with-tests` on the integrated diff.

```bash
swarm-run recon . --files src/a.ts,src/b.ts
agent-checkout create-many w1 w2
swarm-run gate - <<'JSON'
{
  "repo":".",
  "base_rev":"@-",
  "slices":[
    {"id":"w1","workspace":"../repo.w1","owned_globs":["src/a/**"],"required_files":["src/a/mod.ts"],"verify_cmd":"bun test src/a"}
  ]
}
JSON
agent-checkout land w1 w2
agent-checkout status --json
```
