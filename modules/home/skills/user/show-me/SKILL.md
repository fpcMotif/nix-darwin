---
name: show-me
description: Explain the current topic visually with concise diagrams, code trees, diffs, or HTML.
---

Help the user understand the current topic visually. Skip preamble, keep prose brief, and pick the smallest view that makes the point clear.

Pick the view from what the question is about:

- Logic or an algorithm: pseudocode.
- Runtime control flow: a call tree.
- UI structure: a component tree, carrying the key state and the module boundary on the nodes that have one.
- File ownership or a layout move: a shallow file tree, one short comment per folder saying what it owns.
- Interaction, control flow, or state transitions: Mermaid (`sequenceDiagram`, `flowchart`, `stateDiagram-v2`).
- What changes inside an existing structure: `diff` over any of the shapes above.
- Mostly new code, or a shape the user will copy: a full code block.
- A UI comparison, layout, or dense concept that exceeds Mermaid: one focused HTML file matching the project's palette and typography, opened with `open path/to/show-me-{description}.html`.

Place each visual next to the short text it supports. Keep only the calls, files, props, states, and boundaries needed to answer the current question.

Done when one view answers the question that was asked, and nothing in it goes unused by that answer.
