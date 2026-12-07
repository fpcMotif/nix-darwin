---
name: emil-unslop-code
description: Strip AI code tells such as narrated comments, catch theater, silent fallbacks, casts, and dead scaffolding.
---

# Unslop Code

Sweep generated code in order, preferring deletion and loud failure over wrappers and silent fallbacks:

1. **Comments**: Keep only comments stating a constraint, unit, tradeoff, or bug workaround the code cannot express. Delete narrated statements, diff notes (`Updated`, `Fixed`), section banners, signature-restating docstrings, and commented-out code.
2. **Defensive theater**: Delete checks on invariants types already guarantee, log-and-rethrow catch blocks, silent fallbacks (`catch { return [] }`, `?? default` masking failed fetches), repeated inner-layer validation, and redundant boolean/optional-chain padding. Validate once at the input boundary and let broken primary paths fail loudly.
3. **Types**: Replace `as any`, `as unknown as T`, `@ts-ignore`, and silencing `!` with boundary parsing or narrowed types. Keep a cast only with a stated invariant.
4. **Naming**: Replace structural placeholders (`data`, `result`, `item`, `temp`, `handler`) with domain nouns. Delete `V2`, `New`, and `Enhanced` suffixes by updating internal callers and taking the canonical name.
5. **Structure**: Inline one-call pass-through wrappers, drop single-caller options objects and speculative flags, reuse existing repo helpers instead of reimplementing them, remove unrequested compatibility aliases, and delete dead imports, stubs, and `TODO` scaffolding.
6. **Logging & tests**: Delete debug and emoji logs; match the repo's operator log format. Never delete, skip, or weaken a test to make a run pass, and assert independent boundary outcomes rather than mirroring implementation math.
7. **Scope**: Revert drive-by reformatting or renames outside the task's diff so the result reads like the surrounding codebase wrote it.
