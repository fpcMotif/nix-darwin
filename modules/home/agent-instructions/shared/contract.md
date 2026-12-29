## Working contract

- **Packages**: `bun`/`bunx` (`pnpm` if required, no `npm`/`npx`/`yarn`), `uv run` (Python), `mbx build` (Rust).
- **Commands**: Shortest one-call command with `bgrep`, `bfd`, `bdu`, `bjq`, `bawk`, `blsd`, `bat`, `eza`, `sg`, `procs`, `hyperfine`, `delta`, `z DIR && CMD`. Filter output.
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

- **Zero-LLM first**: Run auto-detected repo checks with `swarm-run verify`, multi-span/outline reads with `swarm-run spans`, ad-hoc parallel checks with `swarm-run cmd`, AST edits with `sg -U`, and dependent or sharded shell runs by piping JSON to `swarm-run dag -` or `swarm-run fanout -`.
- **Parallel waves**: Partition edits into disjoint file slices and dispatch each ready wave in one turn (`run_in_background`).
- **Scope**: Work inline unless tasks split across disjoint files, context sweeps, or fresh checks (cap concurrency at 12).
- **Pre-packed brief**: Run `swarm-run recon DIR --files a,b` once; pass goal, constraints, exact `file:line`, shared types, owned globs, checkout path, verify command, and compact return shape.
- **Gate and land**: Workers batch tool calls per turn, write large details to disk, and return concise verdicts. Before `agent-checkout land`, pipe the slice spec to `swarm-run gate -` until `completeness_ok` and `disjoint_ok` pass, retry failed shards only, and verify the integrated diff.

## Completion

- **Finish**: Verify outcome (including startup/visual checks). List blockers under What I need from you.
- **Verify**: Check changed behavior. VCS (`commit`, `push`, `land`) runs no test suites; `jj pr` runs `hk check` itself. Inspect boundary output.
- **Diagnose**: Cite measurement first. Test shared assumption after 2 failed fixes.
