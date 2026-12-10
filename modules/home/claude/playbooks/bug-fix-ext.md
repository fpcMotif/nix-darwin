---
extends: bug-fix
when: Non-trivial bug investigation and regression fixes.
---

- **After** "Reproduce it yourself on the matching surface via the driver skill" use `diagnosing-bugs` to isolate the tightest failing red loop before binary-searching hypotheses.
- **Before** "Run **Opening a PR**." apply `deprecation-and-migration` (Expand/Contract) if schema or public API contracts shift, and run `blast-radius` when shared contracts or cross-module callers are affected.
