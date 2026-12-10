---
name: installer
description: "Audit and run remote shell installers through ax and bashka without curl."
disable-model-invocation: true
---

# Remote Installer Execution

Stream shell install scripts through `bashka` AST analysis and sandbox tracking, using `ax` as the fetcher.

## Workflow

### 1. Audit (Dry-Run)
Inspect AST findings and risk score without executing:

```bash
ax <URL> --body | bashka --check
```

Exit codes: `0` clean, `1` neutral, `2` red, `3` strong gate. Non-zero: inspect flagged AST lines before proceeding.

### 2. Install and Register
Execute and record created binaries in the install registry:

```bash
ax <URL> --body | bashka --name <pkg> [--yes]
```

- `--name <pkg>`: required for clean tracking in `~/Library/Application Support/bashka/installed.toml` (macOS) or `~/.local/share/bashka/installed.toml` (Linux).
- `--yes`: auto-approves safe prompts up to the strong gate.

### 3. Verify
```bash
bashka info <pkg> && <pkg> --version
```

---

## Constraints

- **`ax --body` mandatory**: bare `ax` emits JSON metadata, triggering `bashka`'s `not_a_script` rejection.
- **Lifecycle**:
  - `bashka list`: view tracked packages.
  - `bashka remove <pkg>`: delete all recorded binaries and created directories.
  - `bashka update <pkg>`: cannot auto-refetch packages piped from `ax` (`Source: <stdin>`); re-run `ax <URL> --body | bashka --name <pkg> --yes` to update.
