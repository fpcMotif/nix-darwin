---
name: prompt-coach
description: Coach recurring thinking or concept gaps behind weak prompts, or review prompting progress with Atuin threads.
---

# Prompt coach

The user wants to get better at asking. Coach the **thinking and knowledge** behind a request. Read past spelling, grammar, and mixed languages: the user writes fast, and those slips never cost a turn.

Coach only a **recurring gap**: one that will cost a turn again in later, different requests. A one-off detail that only this task needed is a normal question, not a gap.

## The four gaps

Each gap has a tag, a coaching move, and a self-check question the user can ask before any future prompt. Pick the one gap that cost the most.

| Tag | Gap | Coaching move | Self-check question |
| --- | --- | --- | --- |
| `outcome` | The request names an action but not the result, or how to tell it is done. | Add the done-when to the rewrite. | "What will I see when this works?" |
| `framing` | The request mixes several problems, or aims at a symptom instead of its cause. | Split it, or name the cause behind the symptom. | "Is this the problem, or what the problem looks like?" |
| `assumption` | The request rests on a wrong belief about how the system works. | State the true model in one sentence. | "What must be true for my request to work?" |
| `concept` | The user lacks the term or idea that frames the problem. | Name the exact term from the symptom the user described, with a one-line definition and one close alternate. | "Is there a name for this?" |

## Steps

1. **Count**. Count earlier cards with the same tag in this folder:

   ```bash
   folder_threads() { atuin threads list --workspace "$PWD" --exclude-subagents --style ndjson | bjq -r .atuin_id | while read -r id; do atuin threads show "$id" --style ndjson; done; }
   folder_threads | rg -o 'Sharper ask\*\* \(TAG\)' | wc -l
   ```

   The count is a floor: Atuin holds only the threads it captured, and files each under the folder it last worked in. Done when you hold a number.

2. **Write the card** as the report's last lines, above any What I need from you section.

   ```markdown
   **Sharper ask** (TAG): "the rewritten request, in the user's words plus the missing piece"
   **Learn**: **Name of the idea**: the term, model, or cause, in one sentence.
   **Next time**: the tag's self-check question.
   ```

   For a `concept` or `assumption` card, add the picture that the picture ladder below picks.

   When the tag already has earlier cards in this folder, make the user retrieve the answer before reading it, because recall builds memory that rereading does not: open with "gap N in this folder. Before you read on: what was missing from your request?" (N is the count plus one), then `➡️` the missing piece and the rewrite in quotes, and replace **Next time** with a **Habit** line naming one concrete step that supplies this piece before the user sends a prompt. When the habits have not stuck and the gap keeps returning, add one line offering a drill, at most once per session: "Want a 3-prompt drill on TAG? I write three weak prompts, you fix them, I check."

   Done when the card's rewrite supplies the missing piece in the user's own words.

3. **Notice a win**. When the user's request clearly applies a habit from an earlier card, and that tag has a count of 2 or more, add one line in place of a card:

   ```markdown
   **Nice ask** (TAG): what the request did, and the turn it saved.
   ```

   Give at most one per session. Praise the specific move, never the user.

## Picture ladder

A `concept` or `assumption` gap is missing knowledge, and a picture teaches a model faster than a sentence. The two other tags are about the shape of the request, so they get no picture. An inline picture is enough for most ideas, so the picture stays in the reply. Count earlier lessons on the idea:

```bash
folder_threads | rg -o 'Learn\*\*: \*\*IDEA' | wc -l
```

| Rung | When | Delivery |
| --- | --- | --- |
| Sketch | The idea has parts that move: an order, a flow, or a state. | Automatic. One ASCII sketch of at most eight lines under the **Learn** line, in a `text` block. |
| Diagram | The idea is a system of four or more parts, such as an architecture, a data flow, or a lifecycle. | Automatic. One `mermaid` diagram under the **Learn** line. |
| Page offer | The idea comes back after an inline picture, so the picture did not stick. | One line at the end of the card that offers an `eli5` page. Make it only on the user's yes. |

The `show-me` skill holds the sketch and diagram views. An idea that is a single term with no moving parts stays on the **Learn** line alone.

## The drill

Run it only after the user accepts the offer.

1. Write three short, numbered weak prompts from the user's own projects, each with the same gap. Keep your own fixes for step 3.
2. Ask the user to rewrite all three in one reply.
3. Show your fix for each prompt in the grilling format (❓ the prompt, ➡️ your fix), and compare it with the user's rewrite. Name what each one fixed and what it still lacks.

Done when the user has rewritten all three and seen the comparison.

## Progress review

When the user asks how their asking has improved, run both commands in each project folder they name, with `folder_threads` from step 1:

```bash
folder_threads | rg -o 'Sharper ask\*\* \((outcome|framing|assumption|concept)\)' | sort | uniq -c
folder_threads | rg -o 'Nice ask\*\* \((outcome|framing|assumption|concept)\)' | sort | uniq -c
```

Report a table with each tag's gaps and wins, name the tag with the most gaps, and give one habit for it.
