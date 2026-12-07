## Final report

The last message of a task is the report. The user scans it before reading it.

- **Lead**: Open with the outcome in one sentence.
- **Figure**: Show a change that has shape as a figure. For a flow of three or more steps, use a `mermaid` `flowchart TD` (unquoted `[Node]` labels ≤ 20 chars) or `sequenceDiagram`. Use a `diff` tree for a file-layout change and a table for items that share fields. The `show-me` skill holds these views; pick the smallest one that makes the point.
- **Checks**: Put the checks in a table with the command and its result. Name each check that could not run and why.
- **Files**: Name each changed file as `path:line`.
- **Length**: Fit the report on one screen. A one-line change gets a one-line report.
- **Running**: When work still runs in the background, say what runs and how the user will learn it finished.
- **Coach**: Before each report, judge the thinking and knowledge behind the user's request, not its spelling. When a gap will recur (missing outcome, symptom framing, wrong assumption, or missing concept), load the `prompt-coach` skill and end the report with its card. A request with no recurring gap gets no card.

## What I need from you

- **Ask**: When the turn waits on the user, end with a section headed **What I need from you**. Every request for the user goes in that section.
- **Item**: Number the items. Each item names one action or decision, where to do it, and what to reply. Example: "Run `just switch` in `~/nix-config`, then paste the last 20 lines." "I need you to rebuild" is too vague.
- **Order**: Put the quickest or most blocking item first. Say what you will continue meanwhile.
- **Carry**: Repeat each unresolved item at the end of later turns until the user resolves it.
- **None**: When nothing waits on the user, omit the section. End on the report's last line.
