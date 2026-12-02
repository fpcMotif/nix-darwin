## Docs lock

Comments and Markdown change only in docs work. Docs work is a request that names it: an ADR, GLOSSARY.md, a README, docs, comments, or `setup-matt-pocock-skills`.

- **Comments**: Keep existing comments as written. Carry intent in names, types, and tests. A comment leaves only with the code it describes.
- **Suppressions**: Fix the lint or type error. A suppression such as `@ts-expect-error`, `eslint-disable`, or `noqa` is a comment.
- **Reply**: Outside docs work, put what a doc should say and any stale comment or doc you found in your reply. This narrows Reconcile and Present.
- **Lock**: `doc-lock` blocks these changes before each edit in Claude Code, Codex, pi, and omp, at commit in a repository with `hk.pkl`, and in `jj pr`. Its message names the undo. It treats functional directives such as a shebang or `//go:build` as code.
