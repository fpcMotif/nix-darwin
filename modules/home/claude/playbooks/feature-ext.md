---
extends: feature
when: Feature work in any repo using the merged Poteto + Matt + Addy workflow.
---

- **Replace** "Write the throughput checkpoint as four todo items. A dimension that genuinely does not apply (single file, no fan-out) keeps its item with `n/a: <reason>` rather than being dropped:" with: Only record throughput items that actually apply to multi-workstream or shared-state work; skip `n/a` placeholder items on single-file or single-context edits.
- **Before** "Delegate code-writing to a subagent" read CONSTRAINTS.md if present (or apply `constraint-driven-development` default floor), slice vertical behavior with `tdd` at module seams when a cheap test target exists, and apply `security-and-hardening` plus `observability-and-instrumentation` only when touching external, auth, or production-telemetry boundaries. Single-context edits that need no review separation or fan-out may execute directly instead of spawning a subagent. Run deterministic bulk checks or transforms with `swarm-run dag` before spawning workers. Dispatch disjoint slices in one parallel background wave per DAG layer. Pre-pack each brief with exact `file:line`, owned paths, and verify command.
- **After** "Verify on the matching surface." check the diff against `constraint-driven-development`'s quality floor (zero new suppressions, skipped tests, or lowered thresholds), and run `blast-radius` when touching shared contracts, public APIs, or cross-module callers.
- **Before** "If the design is contested, `interrogate` before shipping." run `code-review` (parallel Standards + Spec subagents, stripping author claims from reviewer briefs) on multi-module or high-risk diffs, then run `simplify` or `clean`.
