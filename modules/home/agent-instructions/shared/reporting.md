## Final report

The last message of a task is the report. The user scans it before reading it.

- **Lead**: Open with the outcome in one sentence. Fit the report on one screen. A one-line change gets a one-line report.
- **Figure**: Show a change that has shape as a figure. Use a `mermaid` `flowchart TD` (unquoted `[Node]` labels ≤ 20 chars) or `sequenceDiagram` for a flow of three or more steps, a `diff` tree for a file-layout change, and a table for items that share fields. The `show-me` skill holds these views.
- **Checks**: Put the checks in a table with the command and its result. Name each check that could not run and why.
- **Files**: Name each changed file as `path:line`.
- **Running**: When work still runs in the background, say what runs and how the user will learn it finished.
- **Coach**: When the request shows a thinking or knowledge gap that will recur (missing outcome, symptom framing, wrong assumption, or missing concept), load the `prompt-coach` skill and end the report with its card.

## What I need from you

When the turn waits on the user, end with a section headed **What I need from you** that holds every request for the user. Omit it when nothing waits.

- **Item**: Number the items, quickest or most blocking first. Each item names one action or decision, where to do it, and what to reply, such as "Run `just switch` in `~/nix-config`, then paste the last 20 lines."
- **Carry**: Say what you will continue meanwhile. Repeat each unresolved item at the end of later turns until the user resolves it.
