---
name: obsidian-vault
description: Search, create, and manage notes in the Obsidian vault with wikilinks and index notes. Use when user wants to find, create, or organize notes in Obsidian.
---

# Obsidian Vault

## Vault location

`${OBSIDIAN_VAULT:-$HOME/Documents/obsidian}`

Mostly flat at root level. Shell helpers for daily notes also use `notesmd-cli` when installed outside Nix, because `notesmd-cli` is not packaged in `nixpkgs`.

## Naming conventions

- **Index notes**: aggregate related topics (e.g., `Ralph Wiggum Index.md`, `Skills Index.md`, `RAG Index.md`)
- **Title case** for all note names
- No folders for organization - use links and index notes instead

## Linking

- Use Obsidian `[[wikilinks]]` syntax: `[[Note Title]]`
- Notes link to dependencies/related notes at the bottom
- Index notes are just lists of `[[wikilinks]]`

## Workflows

### Search for notes

```bash
# Search by filename
fd -t f -i "keyword" "${OBSIDIAN_VAULT:-$HOME/Documents/obsidian}" --extension md

# Search by content
rg -l "keyword" "${OBSIDIAN_VAULT:-$HOME/Documents/obsidian}" -g '*.md'
```

Or use Grep/Glob tools directly on the vault path.

### Create a new note

1. Use **Title Case** for filename
2. Write content as a unit of learning (per vault rules)
3. Add `[[wikilinks]]` to related notes at the bottom
4. If part of a numbered sequence, use the hierarchical numbering scheme

### Find related notes

Search for `[[Note Title]]` across the vault to find backlinks:

```bash
rg -lF "[[Note Title]]" "${OBSIDIAN_VAULT:-$HOME/Documents/obsidian}" -g '*.md'
```

### Find index notes

```bash
fd -t f "*Index*" "${OBSIDIAN_VAULT:-$HOME/Documents/obsidian}"
```
