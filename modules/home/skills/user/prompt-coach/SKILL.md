---
name: prompt-coach
description: "Coach recurring thinking or concept gaps in prompts, or review with recall."
---

# Prompt coach

Coach the **thinking and knowledge** behind a request. Ignore spelling, grammar, and mixed-language slips. Coach only a **recurring gap** that will cost a turn in later different requests, not a one-off task detail.

## The four gaps

Pick the one gap that cost the most:

| Tag | Gap | Coaching move | Self-check question |
| --- | --- | --- | --- |
| `outcome` | Names an action without result or done-when | Add done-when to rewrite | "What will I see when this works?" |
| `framing` | Mixes problems or targets symptom over cause | Split or name root cause | "Is this the problem, or what the problem looks like?" |
| `assumption` | Wrong belief about how the system works | State true model in one sentence | "What must be true for my request to work?" |
| `concept` | Lacks the framing term or idea | Name term, one-line definition, one close alternate | "Is there a name for this?" |

For a frontend `concept` gap, quote `emil-engineering-vocabulary` when it is in the skill list.

## Steps

1. **Count**: run in this folder (`recall` caps hits, so the count is a floor). Done when you hold a number:

   ```bash
   recall grep 'Sharper ask\*\* \(TAG\)' | rg -c 'Sharper ask'
   ```

2. **Write the card** as the report's last lines, above `What I need from you`.

   - **Count 0 or 1** (full card, plus Picture ladder for `concept` or `assumption`):

     ```markdown
     **Sharper ask** (TAG): "rewrite in the user's words plus the missing piece"
     **Learn**: **Name of the idea**: term, model, or cause in one sentence.
     **Next time**: the tag's self-check question.
     ```

   - **Count 2 or 3** (retrieval card, where `N` is count plus one):

     ```markdown
     **Sharper ask** (TAG), gap N in this folder. Before you read on: what was missing from your request?
     ➡️ the missing piece, then the rewrite in quotes.
     **Habit**: one concrete step that supplies this piece before sending.
     ```

   - **Count 4+**: write the retrieval card, then offer one drill in one line (at most once per session): `"Want a 3-prompt drill on TAG? I write three weak prompts, you fix them, I check."`

   Done when the rewrite supplies the missing piece in the user's words.

3. **Notice a win**: when the request applies a habit from an earlier card and that tag has count 2+, replace the card with one line (max once per session, praise the move not the user):

   ```markdown
   **Nice ask** (TAG): what the request did, and the turn it saved.
   ```

## Picture ladder

Only `concept` and `assumption` gaps get pictures. Count earlier lessons on the idea:

```bash
recall grep 'Learn\*\*: \*\*IDEA' | rg -c 'Learn'
```

| Rung | When | Delivery |
| --- | --- | --- |
| Sketch | Idea has moving parts (order, flow, state) | Automatic `text` ASCII sketch (max 8 lines) under **Learn** |
| Diagram | System of 4+ parts (architecture, flow, lifecycle) | Automatic `mermaid` diagram under **Learn** |
| Page offer | Idea recurs after an inline picture | End card with one line offering an `eli5` page (build only on yes) |

Use `show-me` for sketch and diagram views. Single static terms stay on **Learn** alone.

## The drill

Run only after the user accepts:

1. Write three short, numbered weak prompts from the user's projects sharing that gap (hold your fixes for step 3).
2. Ask the user to rewrite all three in one reply.
3. Show your fix for each (`❓` prompt, `➡️` your fix), compare with the user's rewrite, and name what worked and what remains missing.

Done when all three are rewritten and compared.

## Progress review

Run both commands in each project folder the user names:

```bash
recall grep 'Sharper ask\*\* \((outcome|framing|assumption|concept)\)'
recall grep 'Nice ask\*\* \((outcome|framing|assumption|concept)\)'
```

Report a table of gaps and wins per tag, name the highest-gap tag, and give one habit for it.
