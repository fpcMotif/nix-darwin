---
name: review-diagrams
description: "Draw evidence-checked Mermaid diagrams of code flows, state machines, and diffs for review."
disable-model-invocation: true
---

# review-diagrams

Each diagram answers one reviewer **question** with a fenced `mermaid` block in Markdown as the source of truth. Every node and edge cites code (`file:line`) or a spec section. Code/spec contradictions are **findings**.

## Steps

1. **Question**: state one flow, state set, or structure in one sentence.
2. **Type**: pick from Choose the type.
3. **Evidence**: read code or spec behind every node and edge, recording `file:line` or spec section.
4. **Draw**: follow Layout and Draw rules.
5. **Check**: run `bun <this skill's folder>/scripts/pele-check.ts FILE...` on each `.md` or `.mmd` file, fixing errors at `file:line:column` until exit 0.
6. **Deliver**: choose a view from Views.

## Layout

Three parts in order (parsed by `pele-check.ts`):

1. **Headline**: line above the fence answering the question in plain words (12 words max).
2. **Fence**: the `mermaid` block.
3. **Evidence**: bullet list directly below the fence, one item per node or edge group with `file:line`. Findings start with bold numbers (`**F1**`).

## Views

| Reader | View |
| --- | --- |
| PR body, review comment, spec file | Raw Markdown layout |
| Shareable page | Claude Code: run check with `--html OUT.html --artifact`, publish `OUT.html` with Artifact tool. Elsewhere: run `--html OUT.html` and send file |
| Chat quick point | `show-me` skill with checked block |
| Subagent | Paste block as shared model and ask for edges the code contradicts (`file:line`) |

`--html` builds a self-contained page (build-time SVGs, no external scripts) with headline, type badge, finding count, top-level state **walker** (composite inner states draw but do not walk), **Copy XState** (`createMachine`), **Copy Mermaid**, evidence, source, light/dark themes, and phone layout.

## Choose the type

| Question | Type |
| --- | --- |
| Steps and branching logic | `flowchart` |
| Callers, callees, and call order | `sequenceDiagram` |
| States and event transitions | `stateDiagram-v2` |
| Team or system ownership per step | `swimlane-beta` |
| Commands, events, and read views | `eventmodeling` |
| Services, modules, and dependencies | `C4Container`, `C4Component`, `architecture-beta` |
| Types and contracts | `classDiagram` |
| Records and cardinality | `erDiagram` |
| Component-to-requirement mapping | `requirementDiagram` |
| Agents, tools, and inputs in a run | `agentflow-beta` |
| Branch splits and merges | `gitGraph` |
| Work order and overlap | `gantt`, `timeline` |

Syntax: <https://pele.run/examples> (no ZenUML or other Mermaid plugins). GitHub lags Pele on `-beta` types, so prefer non-beta in PRs or link the HTML review page alongside `-beta`.

## Draw rules

- **One question**: split around 15 nodes.
- **Few words**: 1 to 3 words per node using `GLOSSARY.md` or code names. Put detail in Evidence.
- **Edge labels**: write the condition or event (`refund approved`, `POST /orders`), which the walker and XState export read.
- **Diffs**: draw changed nodes and direct neighbors with the classes below.
- **Findings**: mark with `finding` and put its number on the node or edge label.

```text
classDef added stroke:#2da44e,stroke-width:2px
classDef changed stroke:#bf8700,stroke-width:2px
classDef removed stroke:#6e7781,stroke-dasharray:4 3
classDef finding stroke:#cf222e,stroke-width:3px
```

## Example

A replayed webhook can un-refund an order.

```mermaid
stateDiagram-v2
  classDef changed stroke:#bf8700,stroke-width:2px
  classDef finding stroke:#cf222e,stroke-width:3px
  [*] --> Pending
  Pending --> Paid : payment captured
  Paid --> Refunding : refund requested
  Refunding --> Refunded : provider confirms
  Refunding --> Paid : provider rejects
  Refunded --> Paid : F1 webhook replay
  class Refunding changed
  class Refunded finding
```

- `Paid --> Refunding`: `src/orders/refund.ts:42`
- `Refunding --> Paid`: `src/orders/refund.ts:77`
- **F1**: `src/webhooks/payment.ts:31` sets `Paid` on any capture event. Spec section 4.2 says `Refunded` is final.
