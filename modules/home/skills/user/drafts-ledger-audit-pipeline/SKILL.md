---
name: drafts-ledger-audit-pipeline
description: "Run multi-month drafts-ledger digests with primary-source auditing and file-backed JXA writes over 50 KB."
---

# Drafts Ledger Pipeline Execution & Snapshot Audit

Execute full `drafts-ledger` syntheses across large date windows without corrupting existing ledger drafts.

## 1. Safety & invariance

- **Preserve existing ledgers**: run `drafts-ledger search "Capture Ledger"` and never pass existing ledger UUIDs to `append`, `prepend`, or JXA updates.
- **File-backed JXA over 50 KB**: `drafts-ledger create` uses `drafts://` URLs, which truncate past 50 KB to 100 KB. For digests over 50 KB, write UTF-8 markdown to disk and load it via `osascript -l JavaScript` (`$.NSString.stringWithContentsOfFileEncodingError(path, $.NSUTF8StringEncoding, null).js`) into `Application("Drafts")` (`app.Draft({ content }).make()` to create, or `app.drafts.byId(uuid)` with `d.exists()` to update).
- **Golden Rule (300 KB / ~5,000 lines ceiling)**: CloudKit rejects records approaching 1 MB. Offload master catalogs to `~/Desktop/Drafts_Oversized_Catalogs/`, write back concise digests with artifact or file pointers, partition historical consolidations by quarter or month, and get explicit user confirmation before any write or mutation.
- **Transactional mutation gate**: snapshot `content`, `uuid`, `ZFOLDER`, `tagList`, and `flagged` into a rollback JSON map, reconcile 100% of target UUIDs on disk, mutate only the confirmed manifest via JXA, verify post-mutation counts, and retain the rollback map.
- **`Changes.sqlite` invariant**: never delete rows or treat `ZPROCESSED = 0` as orphans (`ZPROCESSED = 0` is the active CloudKit sync backlog).
- **Deduplicate URLs**: move duplicate single-URL drafts to trash via JXA (`drafts-jxa-batch-ops`), keeping the richest annotated draft per URL.

## 2. Enrichment & caching

Caches live in `~/.cache/drafts-ledger/{repos,tweets,youtube,arxiv,web}.jsonl`:

1. Run `drafts-ledger enrich <items.jsonl> --dry-run` to check cached vs uncached counts before live sweeps.
2. Enrich by kind: repos via GitHub GraphQL (100/query), arXiv via Export API (50/query), YouTube via oEmbed (`--concurrency 24`), x.com via `https://api.fxtwitter.com/<user>/status/<id>` (8 to 12 workers), and web meta tags (`og:title`, `og:description`, `<title>`) with 32 workers skipping `instagram.com`, `threads.com`, `drive.google.com`, and `amazon.*`.

## 3. Primary-source audit

1. Collect all unique URLs from `best_writing`, bucket `top_highlights`, and `install_or_adopt`.
2. Cross-reference each URL against cache or live snapshots.
3. Verify: URL exists in `items.jsonl` (`rg -F`, query string stripped), claim agrees with real content/author/stars/abstract, zero raw JSON fragments (`": {`, `"key":`) and zero LaTeX preambles (`\documentclass`), and 404s match historical `items.jsonl`.

## 4. Render & delivery

1. Build `digest.json` matching `drafts-ledger render`.
2. Render HTML and Markdown:

   ```bash
   drafts-ledger render W/digest.json --out W/digest.html --title "Capture Ledger, <Period>" --sub "Drafts app · <Count> single-link captures"
   ```

3. Prepend the artifact link (`file://...` or artifact URL) on line 3 of the `.md` twin.
4. Create the new draft with tags `summary`, `<period-tag>`, `github`, `twitter`, `blog` (`drafts-ledger create` up to 50 KB, file-backed JXA above 50 KB). Keep notes <= 300 KB, or split by month and offload master catalogs to `~/Desktop/Drafts_Oversized_Catalogs/`.
