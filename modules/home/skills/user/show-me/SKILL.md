---
name: show-me
description: "Explain the topic visually with diagrams, code or file trees, diffs, or HTML."
---

Skip preamble, keep prose brief, and pair each visual with its text. Keep only calls, files, props, states, and boundaries needed for the question.

- **Pseudocode** (logic/algorithm):

```text
on(save)
  if unchanged
    return cached
  write content
  return fresh
```

- **Call tree** (runtime flow):

```text
submitForm
  createSession
    persistPrompt
    launchAgent
  navigateToSession
```

- **Component tree** (state and module boundaries):

```tsx
<SessionPage> (apps/example/src/routes/session.tsx)
  useSessionEvents()
  <SessionToolbar>
    <RunSkillButton> (packages/ui)
```

- **Shallow file tree** (ownership/layout):

```text
src/
├── commands/   # parses user actions
├── sessions/   # owns session state
└── transport/  # sends API requests
```

- **Mermaid** (interactions/transitions):

```mermaid
sequenceDiagram
    User->>UI: choose command
    UI->>Daemon: send prompt
    Daemon-->>UI: stream result
```

- **Diff** on any shape above (`src/`, component/call tree, pseudocode):

```diff
 src/
 ├── commands/
+│   └── show-me.ts
-└── transport.ts
+└── transport/
+    └── client.ts
```

- **Full block**: when mostly new or copyable target is needed.
- **Focused HTML**: match project palette and typography, then run `open path/to/show-me-{description}.html`.
