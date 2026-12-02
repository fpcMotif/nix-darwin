# Agent instructions as an argument

## Problem statement

How might we cut the agent instruction system (Claude, Codex, omp, agy) to a short,
reasoned core without raising how often you correct agents?

## Recommended direction

Measure first. Mine recall for user corrections and tag each one with the rule it maps
to, or "no rule". That gives a baseline correction rate and a receipt per rule.

Then cut mechanically. Each rule a hook already enforces (shell guard, doc-lock, search
routing) becomes one line: what the hook blocks and what to do instead. Each harness gets
a thin adapter over one shared core. agy already has one: the `antigravity` host in
`modules/home/agent-instructions/guides.nix` writes `.gemini/config/AGENTS.md`.

Last, rewrite the core as an argument: a thesis paragraph, the rules with receipts, and a
tension table that says which rule wins when two collide (act vs ask, brevity vs evidence,
delegate vs do it yourself).

## Key assumptions to validate

- [x] Recall holds enough corrections to classify. Test: tag 30 recent corrections.
- [ ] Many rules have no receipt. Test: count rules with zero tagged corrections.
  Partly answered: 16 of 108 rules have a receipt. A rule with no receipt may be
  preventing corrections, so zero receipts alone does not justify a cut.
- [ ] Hook-backed rules need no prose. Test: remove them for a week and watch for repeat blocks.
- [ ] A tension table changes choices. Test: replay 5 past conflict cases with and without it.

## Baseline (2026-12-02)

Source: user-typed follow-up prompts in `~/.claude/projects/*/*.jsonl`, 88 Claude
sessions from 2026-11-28 to 2026-12-02. Codex, omp and agy sessions are not included.
By a manual read, about 40 of 339 follow-ups (about 12%) are corrections. The 30
newest that map cleanly are tagged below.

| Theme | Count | Rule it maps to | Example (paraphrased) |
|---|---|---|---|
| Softened or stopped short of the goal | 7 | Goal (3), Act (2), Proceed (1), Stop (1) | "you said halving is not feasible, but you must do it" |
| Drifted from what was asked | 4 | Goal (3), Local (1) | "not yabai, just spaceman" |
| Report shape | 5 | Running (2), Lead (1), Length (1), none (1) | "so what???" and "go into greatest detail" |
| Claim without evidence | 4 | Transparent (2), Factual (1), Verify (1) | "does the official doc recommend this, or do you just think so" |
| Branch or landing target | 4 | Choose (2), Preserve (1), JJ handoff (1) | "we are on dev, just merge to dev" |
| Code choices | 2 | Match (1), Remove (1) | "this is Preact, why change to a React hook" |
| Wrong assumption, no rule | 4 | none | "I am on the free plan, not Pro" |

Findings:

- Goal drift and softening are the biggest cluster (10 of 30) while the Goal rule
  already exists. More prose will not fix it; a tension-table row or a check will.
- "Too verbose" and "too thin" both appear. Brevity vs detail is a real tension,
  and the deciding signal is whether the user asked to learn.
- 4 of 30 come from wrong assumptions about the user's setup. No rule covers them.

## MVP scope

In: correction baseline, hook-rule pointers, a core of at most 800 words with a tension
table.

Out: behavioural evals per rule. Add those only if the baseline shows rule-specific misses.

## Not doing (and why)

- Rewriting the core first: without receipts it forces connections the evidence doesn't support.
- Per-rule evals now: costly, and the payoff is unknown until the baseline exists.
- Separate full files per harness: that duplicates the core and keeps maintenance pain.
- Trimming the language guides (typescript.md and others): they load on demand, so they don't cost context.

## Open questions

- What counts as a "correction" in recall: any user pushback, or only a repeated one?
- Does Claude Code read `~/AGENTS.md`? The unlanded `retro-hooks` commit assumes it does
  and drops the shared sections from CLAUDE.md. A Claude session on 2026-12-02 loaded only
  `~/.claude/CLAUDE.md` and project files, which suggests it does not.
