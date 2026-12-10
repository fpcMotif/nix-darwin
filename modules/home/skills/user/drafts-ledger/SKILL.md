---
name: drafts-ledger
description: "Digest, search, export, enrich, or write Drafts.app captures via drafts-ledger CLI and file-backed JXA."
---

# Drafts ledger

CLI: `~/.skillshub/drafts-ledger/bin/drafts-ledger.ts` (`--help` for flags). Reads a copy of DraftStore SQLite (DB + WAL + SHM), never locks Drafts, and honors `--dry-run`.

Use CLI for reads (`stats`, `search`, `get`, `export`, `enrich`, `chunk`, `render`), folder cleanup (`clean`), and short writes under 50 KB (`create`, `append`, `prepend` via `drafts://`). Use file-backed JXA (`osascript -l JavaScript`) for digests over 50 KB and existing-draft mutations (`tagList`, `folder`, `flagged`, `content`).

## Golden rules

Keep every draft under 300 KB (or ~5,000 lines):

- **Offload oversized archives**: save master catalogs and raw dumps in `~/Desktop/Drafts_Oversized_Catalogs/`, writing concise digests with pointers back to Drafts.
- **Confirm before writing**: require explicit user confirmation before creating, appending, or mutating any draft.
- **Partition by period**: split historical consolidations by quarter or month under 300 KB.
- **Transactional mutation gate**: snapshot `content`, `folder`, `tagList`, `flagged`, `uuid`, and sha256 into a rollback JSON map and reconcile 100% of UUIDs on disk before JXA runs.
- **Leave `Changes.sqlite` intact**: never delete rows or treat `ZPROCESSED = 0` as orphans (active CloudKit sync backlog).
- **Deduplicate URLs**: drop single-URL capture duplicates, keeping the richest annotated copy.

## Data shapes

Drafts JSON files are bare arrays or JSONL streams without wrapper keys:

| Producer | Shape | Record keys |
|---|---|---|
| `drafts-ledger get --json`, `drafts-intelligence extract`, inbox/rollback dumps | JSON array (`get`: object) | `uuid, created, modified, folder` ("inbox"/"archive"/"trash"), `flagged` (bool), `tags` (string[]), `content` |
| `drafts-ledger export` (`jsonl` default, `json`), `search --json` | JSONL / JSON array | `uuid, date` (YYYY-MM-DD), `modified, folder` (0 inbox, 1 archive, 10000 trash), `flagged` (0/1), `tags, url, domain, bucket, extra, n_urls`, optional `repo, x_user, x_id, dup_count, meta` |

Probe keys first: `jq 'type, (if type=="array" then .[0] else . end | keys)' FILE` (JSONL: `head -1 FILE | jq keys`).

## Branches

### Search or look up

`search "<text>" --since 3m`, `get <uuid>`, `export --format urls`. Done when matches print with UUID and date.

### Write or mutate

- **Under 50 KB**: `create --file note.md --tag <t> --dry-run`, then live.
- **Over 50 KB or existing-draft edits**: read UTF-8 payload/manifest via `NSString`/`NSUTF8StringEncoding` in `osascript -l JavaScript`:

```javascript
ObjC.import("Foundation")
const body = $.NSString.stringWithContentsOfFileEncodingError("/tmp/note.md", $.NSUTF8StringEncoding, null).js
const app = Application("Drafts")
const created = app.Draft({ content: body }).make()
created.tagList = ["summary", "github"]
```

For existing drafts (`tagList`, `folder`, `flagged`, `content`), use `const d = app.drafts.byId(uuid)`, check `d.exists()`, and set fields (or use `drafts-ledger clean` / `drafts-jxa-batch-ops` for batch archive/trash). Done when `get <uuid>` shows the change.

### Digest a period

Keep one work dir `W` across all five steps:

1. **Scope**: `stats --since <window>` (`--max-links 9` drops link dumps). Confirm exclusions and bucket sizes.
2. **Export, enrich, chunk**: `export --since ... --max-links 9 --out W/items.jsonl`, `enrich W/items.jsonl --dry-run` (cached in `~/.cache/drafts-ledger`), `enrich ... --out W/enriched.jsonl`, `chunk W/enriched.jsonl --out W/chunks`. Done when `manifest.json` lists chunks and x.com/GitHub exceed 90% metadata.
3. **Inventory**: `reference/inventory.sh W` writes `installed_skills.md` and `gh_activity.md` across all six skill roots (`skillshub`, `~/.omp/agent/managed-skills`, `~/.pi/agent`, factory/cursor/opencode, Claude plugins).
4. **Read & synthesize**: with workflow opt-in, run `reference/digest-workflow.js` with `{S: W, manifest, profile, period}`. Otherwise run its chunk prompt per chunk via Agent and synthesize. Done when reads equal manifest chunks and every curated URL matches `rg -F` (no query string) in `W/items.jsonl`.
5. **Apply critic & render**: patch `digest.json` with critic addenda (keep addenda as audit trail), then `render W/digest.json --out W/digest.html --title ...`. Publish HTML artifact and write the `.md` twin (<= 300 KB / 5,000 lines, else offload master catalog to `~/Desktop/Drafts_Oversized_Catalogs/`) with the artifact link on line 1 via `create` or file-backed JXA (>50 KB).

## What the data does not confess

- **NOTE is rarely user voice**: usually web clipper `*Source*: [...]() / ___` or share-sheet tweets (`?s=12`). Treat rare first-person CN/EN notes as top signal.
- **`dup×N` is intent**: repeat saves outrank like counts.
- **Bursts are imports**: 100+ YouTube saves on one day are backlog imports.
- **Refute against chunk lines**: embellishing metadata fails verification.
- **SQLite `immutable=1` ignores WAL**: run `export --format json --out FILE` instead of manual `cp ... || fallback`.
