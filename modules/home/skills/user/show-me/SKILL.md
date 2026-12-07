---
name: show-me
description: Explain the current topic visually with concise diagrams, code trees, diffs, or HTML.
---

Help the user understand the current topic visually. Skip preamble, keep prose brief, and pick the smallest view that makes the point clear.

- Show logic or an algorithm as pseudocode:

```text
on(save)
  if content is unchanged
    return cached result
  write new content
  return fresh result
```

- Show runtime control flow as a call tree:

```text
submitForm
  createSession
    persistPrompt
    launchAgent
  navigateToSession
```

- Show UI structure as a component tree with key state and module boundaries:

```tsx
<SessionPage> (apps/example/src/routes/session.tsx)
  useSessionEvents()
  <SessionToolbar>
    <RunSkillButton> (packages/ui)
```

- Show file ownership or a layout refactor as a shallow file tree:

```text
src/
├── commands/       # parses user actions
├── sessions/       # owns session state
└── transport/      # sends API requests
```

- Show component interaction, control flow, or state transitions with Mermaid:

```mermaid
sequenceDiagram
    participant User
    participant UI
    participant Daemon
    User->>UI: choose command
    UI->>Daemon: send expanded prompt
    Daemon-->>UI: stream result
```

- Use `diff` on any of those shapes (component tree, file tree, call tree, or pseudocode) when the point is what changes inside an existing structure:

```diff
 src/
 ├── commands/
+│   └── show-me.ts       # expands the slash command
 ├── sessions/
-└── transport.ts
+└── transport/
+    ├── client.ts
+    └── stream.ts
```

- Show a full code block when most of it is new or the user needs a copyable target shape.

- For a UI comparison, layout, or dense concept that exceeds Mermaid, write one focused HTML file matching the project's palette and typography, then open it with `open path/to/show-me-{description}.html`.

Place each visual next to the short text it supports. Keep only the calls, files, props, states, and boundaries needed to answer the current question.
