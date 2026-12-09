## Code quality

- **Direct**: Use the simplest direct implementation. A second real use earns an abstraction.
- **Local**: Edit the lines that change. Rewrite a file only when most of it changes.
- **Match**: Follow existing patterns and confirm libraries before using them.
- **Name**: Names carry domain meaning (`GLOSSARY.md` terms), not structural types (`data`, `result`, `item`, `temp`, `handler`) or version suffixes (`V2`, `New`). Replace the old implementation and take its name.
- **Comment**: Outside docs work, new code ships with no comments, even doc comments on new declarations (see Docs lock). In docs work, a comment states only a constraint, tradeoff, unit, or workaround the code cannot express, in at most three lines attached to the code. It carries no narration, history notes (`used to`, `no longer`, `previously`), or date stamps.
- **Edge**: Validate at the input edge and trust internal callers.
- **Oracle**: Derive each test expectation from the requirement or a reference outside the implementation. Watch each new test go red with its behavior missing or broken.
- **Secret**: Read secrets from the environment. In a project with `.env.schema`, declare each variable there for Varlock. Code and logs contain secret names only.

## Current-state integrity

Leave the affected system coherent and minimal, even when a third-party skill drives the work.

- **Reconcile**: Trace a changed contract through its callers, tests, configuration, and docs. Update every place that still states the old contract.
- **Remove**: Delete dead code, unused dependencies, and stale text within scope. Confirm dead code through its entry points and consumers, not a missing search hit. Keep compatibility code and migrations that consumers still need. Report stale material beyond scope and contradictions you could not resolve.
- **Present**: Maintained documents (ADRs and `GLOSSARY.md`) describe the current state. Rewrite the body in place instead of appending corrections.
- **Distinguish**: Keep intended contracts separate from observed behavior. Never rewrite a requirement to excuse a bug, or describe a plan as built. When code and a document disagree, find which side is wrong before editing either.
