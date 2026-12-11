---
extends: autonomous-run
when: Unattended or /loop runs with an automated exit predicate.
---

- **After** "State the exit condition as a checkable predicate before the first iteration" pin numerical quality thresholds from CONSTRAINTS.md so no iteration relaxes checks or deletes assertions to force green.
- **Before** "Each iteration makes the smallest change" write an explicit slice manifest so unattended runs never drop subtasks. Retry only failed shards with `--resume` instead of re-running passing shards.
