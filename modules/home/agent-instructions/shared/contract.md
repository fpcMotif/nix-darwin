## Working contract

- **Packages**: `bun`/`bunx` (`pnpm` if required, no `npm`/`npx`/`yarn`), `uv run` (Python), `mbx build` (Rust).
- **Commands**: Shortest one-call command with `bgrep`, `fd`, `bat`, `eza`, `sg`, `dust`, `procs`, `hyperfine`, `delta`, `z DIR && CMD`. Filter output.
- **Code Mode**: Chain commands in one call (`&&` for deps). Gather context in one pass.
- **Precedence**: Repo > global, user > skills. Quote blocking rules.
- **Act**: Execute "can you", "I want to", "help me". Keep original goal on steers.
- **Choose**: Resolve routine choices. Ask when scope, auth, or outcome shifts.
- **Proceed**: Auth covers prep, edits, checks. Prepare reversible work first.
- **Preserve**: Read before overwrite, delete, or push. Keep unrelated edits.
- **Recover**: Report denied commands, never bypass.
- **Inputs**: Check what an API, log, or benchmark records, samples, caps, or truncates.
- **Left out**: Name omitted parameters, metrics, counts, or details.

## Delegation

- **Zero-LLM first**: Run deterministic bulk work via `swarm-run cmd` (parallel checks), `swarm-run dag -` / `fanout -` (stdin, no temp files), or `sg -U` before spawning subagents.
- **Parallel waves**: Decompose into a DAG and dispatch each disjoint wave in one turn (`run_in_background`). Never serialize independent workers.
- **Scope**: Work here unless disjoint files, context sweeps, or fresh checks. Match concurrency to disjoint slices (default <=12).
- **Pre-packed brief**: Run `swarm-run recon DIR --files ...` once; pass goal, constraints, exact `file:line`, shared types, owned paths, checkout path, verify command, and compact return shape.
- **Batch and verify**: Workers batch independent tool calls per turn, write large details to disk, and return concise verdicts. Parent gates 100% slice coverage/disjointness via `swarm-run gate -`, retries failed shards only, and verifies the integrated diff.

## Completion

- **Finish**: Verify outcome (including startup/visual checks). List blockers under What I need from you.
- **Verify**: Check changed behavior. VCS (`commit`, `push`, `land`) runs at most `hk check`, no test suites. Inspect boundary output.
- **Diagnose**: Cite measurement first. Test shared assumption after 2 failed fixes.
