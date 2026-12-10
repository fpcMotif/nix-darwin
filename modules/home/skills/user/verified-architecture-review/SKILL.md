---
name: verified-architecture-review
description: "Gate improve-codebase-architecture deepening candidates against measured code premises."
disable-model-invocation: true
---

# verified-architecture-review

Gate between `improve-codebase-architecture` Explore and reporting. Every card must pass `scripts/ledger-check.ts`. A **premise** is any fact required for the deepening to pay off, including "Check first" lines and counts.

## Steps

1. **Explore**: follow Step 1 of `improve-codebase-architecture` (Skill tool, "improve-codebase-architecture") or start from existing review cards.
2. **Ledger**: write one entry per candidate to `<tmpdir>/architecture-ledger.json` (see Ledger) using only outputs and reads from this run.
3. **Premise**: run the command or read, paste output into `premise.output`, and set `premise.holds` (`true`, `false`, or `"partial"`). Read pinned library, builder, or flag source when named, and verify concrete target items rather than general cases. Compare booleans explicitly in `jq` (`false // null` evaluates to `null`).
4. **Counts**: record `command` and `output` per count, or set `guess: true` (card prints "guess"). When measured `value` differs from `card`, use measured `value` in the card.
5. **Churn**: for brittleness claims, run `git log --oneline -N -- FILE` and classify commits as `rewording` (text only) or `behavior`. Only `rewording` counts as brittleness. Skip `churn` when edits track added items (like a name list) and record as a count instead.
6. **Artifacts**: render and read every generated file touched (settings, guides, host configs). Record each in `artifacts` and defects in `findings`. Report out-of-scope findings separately.
7. **Stale check**: run `git log --oneline -20 -- PATHS`. If recent commits did part of the move, log them in `premise.output`, set `holds` to `"partial"`, and shrink the card.
8. **Verdict**: set `verdict` per Verdict rules, then run `bun <this skill's folder>/scripts/ledger-check.ts <tmpdir>/architecture-ledger.json` until exit 0.
9. **Report**: write Step 2 of `improve-codebase-architecture`, showing verdict, premise result, and `measured` or `guess` counts. Map `DO` to `Strong`, `SHRINK` to `Worth exploring` (describe smaller move), and list `DROP` as one-liners under "Checked and dropped".

## Ledger

```json
[
  {
    "id": "5",
    "title": "Render guide routing from mkHost",
    "premise": {
      "claim": "The four adapters repeat the same routing bullets",
      "command": "rg -n 'TypeScript, Python, Go, or Rust' modules/home",
      "output": "the lines it printed",
      "holds": "partial"
    },
    "counts": [
      { "claim": "copies of the language list", "card": 5, "value": 4, "command": "rg -c 'TypeScript, Python, Go, or Rust' modules/home", "output": "the counts it printed" },
      { "claim": "edits to add a guide", "card": 9, "value": 9, "guess": true }
    ],
    "artifacts": [
      { "path": ".omp/agent/AGENTS.md", "command": "nix eval of the rendered startup guide", "findings": [] }
    ],
    "verdict": "SHRINK",
    "reason": "Keep the bullets as one Markdown file with path placeholders, not prose built in Nix."
  }
]
```

`churn` appears only for brittleness claims as `{ "sha", "kind" }`. `card` is the card value and `value` is the measured count. Paste real output because ellipsis placeholders fail the checker.

## Verdict rules

- **DO**: premise holds, every count is measured, and measured counts match `card`.
- **SHRINK**: premise holds in part, a count shrank, or recent commits did part of the move (name smaller move in `reason`).
- **DROP**: premise fails for the main claim, or no measured count supports it.

Checker limits: a failed or partial premise, a mismatched count, all-guess counts, or churn that is not mostly `rewording` can never be `DO`.
