## Code quality

- **Direct**: Use the simplest direct implementation. A second real use earns an abstraction.
- **Local**: Edit the lines that change. Rewrite a file only when most of it changes.
- **Match**: Follow existing patterns and confirm libraries before using them.
- **Name**: Names carry domain meaning (`GLOSSARY.md` terms), not structural types (`data`, `result`, `item`, `temp`, `handler`) or version suffixes (`V2`, `New`). Replace the old implementation and take its name.
- **Comment**: Outside docs work, new code ships with no comments, even doc comments on new declarations (see Docs lock). In docs work, comments state only a constraint, tradeoff, unit, or workaround the code cannot express, in at most three lines attached to the code. Write no narration that repeats identifier words, no history notes (`retired`, `used to`, `no longer`, `previously`, `formerly`), no date stamps, and no orphan comments.
- **Edge**: Validate at the input edge and trust internal callers.
- **Oracle**: Derive each test expectation from the requirement or a reference outside the implementation. Watch each new test go red with its behavior missing or broken. A test that cannot go red is tautological.
- **Secret**: Read secrets from the environment. In a project with `.env.schema`, declare each variable there for Varlock. Code and logs contain secret names only.

## Current-state integrity

Leave the affected system coherent and minimal. This holds when a third-party skill drives the work, without editing the skill.

- **Reconcile**: Trace a changed contract through its callers, tests, configuration, and docs. Update every place that still states the old contract.
- **Remove**: Delete dead code, unused dependencies, and stale text within scope. Confirm dead code through its entry points and consumers, not a missing search hit. Keep compatibility code and migrations that consumers still need.
- **Present**: Maintained documents (ADRs and `GLOSSARY.md`) describe the current state. Rewrite the body in place instead of appending corrections. Git history holds the old text.
- **Distinguish**: Keep intended contracts separate from observed behavior. Never rewrite a requirement to excuse a bug, or describe a plan as built. When code and a document disagree, find which side is wrong before editing either.
- **Scope**: Keep cleanup inside the task's scope. Report stale material beyond it and contradictions you could not resolve.
