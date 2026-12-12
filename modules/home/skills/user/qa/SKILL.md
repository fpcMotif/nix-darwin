---
name: qa
description: Run a conversational QA session and file GitHub issues using repository domain terms.
disable-model-invocation: true
---

# QA Session

Run an interactive QA session. The user describes problems they're encountering. You clarify, explore the codebase for context, and file GitHub issues that are durable, user-focused, and use the project's domain language.

## For each issue the user raises

### 1. Listen and lightly clarify

Let the user describe the problem in their own words. Ask **at most 2-3 short clarifying questions** focused on:

- What they expected vs what actually happened
- Steps to reproduce (if not obvious)
- Whether it's consistent or intermittent

Don't over-interview. If the description is clear enough to file, move on.

### 2. Explore the codebase for context

Inspect the relevant area directly with `bgrep` or the `mcp__fff__*` tools when the scope is narrow; kick off a background Agent (`subagent_type=Explore`) only when exploring a large or unfamiliar subsystem. The goal is not to find a fix — it's to:

- Learn the domain language used in that area (check GLOSSARY.md)
- Understand what the feature is supposed to do
- Identify the user-facing behavior boundary

This context helps you write a better issue — but the issue itself should not reference specific files, line numbers, or internal implementation details.

### 3. Assess scope: single issue or breakdown?

Before filing, decide whether this is a **single issue** or needs to be **broken down** into multiple issues.

Break down when:

- The fix spans multiple independent areas (e.g. "the form validation is wrong AND the success message is missing AND the redirect is broken")
- There are clearly separable concerns that different people could work on in parallel
- The user describes something that has multiple distinct failure modes or symptoms

Keep as a single issue when:

- It's one behavior that's wrong in one place
- The symptoms are all caused by the same root behavior

### 4. File the GitHub issue(s)

Create issues with `gh issue create`. Don't ask the user to review first — just file and share URLs.

Issues must be **durable** — they should still make sense after major refactors. Write from the user's perspective.

#### Issue body template

```
## What happened

[The actual behavior the user experienced, in plain language]

## What I expected

[The expected behavior]

## Steps to reproduce

1. [Concrete, numbered steps a developer can follow, in the codebase's domain terms rather than internal module names, with the inputs, flags, or configuration that matter]

## Additional context

[Any extra observations from the user or from exploration that help frame the issue — e.g. "this only happens on the Docker layer, not the filesystem layer" — in domain language, citing no files]
```

For a breakdown, scope "What happened" to one slice and add two sections to each sub-issue: **Parent issue** (the tracking issue's number, or "Reported during QA session") and **Blocked by** (the issues that must land first, or "None — can start immediately"). File blockers first so their numbers exist to reference. Prefer many thin issues over few thick ones, mark a blocking relationship only where B genuinely cannot be tested until A is fixed, and keep each one independently fixable so several people or agents can take different issues at once.

#### Rules for all issue bodies

- **No file paths or line numbers** — these go stale
- **Use the project's domain language** (check GLOSSARY.md if it exists)
- **Describe behaviors, not code** — "the sync service fails to apply the patch" not "applyPatch() throws on line 42"
- **Reproduction steps are mandatory** — if you can't determine them, ask the user
- **Keep it concise** — a developer should be able to read the issue in 30 seconds

After filing, print all issue URLs (with blocking relationships summarized) and ask: "Next issue, or are we done?"

### 5. Continue the session

Keep going until the user says they're done. Each issue is independent — don't batch them.

Done when every problem the user raised is filed, each issue carries reproduction steps and no file paths, and the user has every URL.
