# Human-reviewed documents

Cover what is wrong, general mechanism then instance, what changes, what stays unchanged, and evidence in order.

Open with **At a glance** (3 sentences on cause, change, and unchanged behavior). Quote exact evidence, label estimates, put working cases beside failures, add visuals only when clearer. Link `eli5` at the foot for subtle mechanisms. Update body on new evidence.

The document is done when **At a glance** alone states cause, change, and unchanged behavior.

## Issues

1. **Vet**: Verify code behind findings, drop contradicted ones, cite read `file:line`.
2. **Write**: Include **At a glance**, **Background** (context + how to change), **Diagram** (for complex or multi-part issues: checked `review-diagrams` skill flowchart/sequence + `file:line` evidence list, only place `to-spec` names paths), and **Related issues** (links or "None"). `to-spec` keeps its template between Background and Diagram.
3. **Label**: Apply `ready-for-agent`, `ready-for-human`, or `needs-triage`.
4. **Explain**: Link an `eli5` skill page at the foot when the mechanism is subtle or multi-layered.
5. **Link**: Create batch issues first, then fill real **Related issues** links.

Done when each issue has the required sections, 1 label, any needed `eli5` link, and dropped findings listed.

## ADRs and domain documents

ADRs and `GLOSSARY.md` follow the `domain-modeling` skill (or match `docs/adr/` and `GLOSSARY.md`).

- **Glossary**: 1-2 plain sentences per term plus `_Avoid_:` conflicts. Omit paths, functions, code rules.
- **ADR format**: `# Title`, `Status: accepted` (or `deferred`), short paragraph (problem, decision, reason), `## Considered options` (alternatives and why they lost), `## Consequences and trade-offs` (effects, cost, reversal condition). Omit implementation detail unless it is the decision.
- **Lifecycle**: Read code and ADRs first, mark unbuilt behavior proposed. Rewrite ADRs in place on changes, delete obsolete ones and repair links without reusing numbers (check Git history), never add update banners. Keep `GLOSSARY.md`, ADRs, and code aligned. Decisions do not authorize code edits.
