---
extends: feature
when: Feature work in any repo using the merged Poteto + Matt + Addy workflow.
---

- **Before** "Delegate code-writing to a subagent" read CONSTRAINTS.md (or apply `constraint-driven-development` default floor), slice vertical behavior with `tdd` at module seams, and apply `security-and-hardening` plus `observability-and-instrumentation` on external or auth boundaries.
- **After** "Verify on the matching surface." run Addy's `floor-guard` check on the diff (zero new suppressions, skipped tests, or lowered thresholds) and run `blast-radius` to prove cross-module safety.
- **Before** "If the design is contested, `interrogate` before shipping." run `code-review` (parallel Standards + Spec subagents) stripping author claims and reasoning from reviewer briefs, then run `simplify` or `clean`.
