---
name: clean
description: "Polish your current diff before handoff while preserving behavior and scope."
disable-model-invocation: true
---

# Clean

Polish the current diff while keeping intended behavior, scope, and neighboring conventions.

1. Read the current diff and enough context to judge each change.
2. Remove dead code, temporary logging, and new duplication.
3. Reuse existing helpers where they fit. Skip unrelated refactors.
4. Inspect the resulting diff and run required plus behavior checks.

Preserve agreed visual design in UI code. For PR handoff, state the change and verification in title and body. Commit, push, and merge only with authorization.

Done when each changed hunk is inspected and cleanup risks are resolved or reported.
