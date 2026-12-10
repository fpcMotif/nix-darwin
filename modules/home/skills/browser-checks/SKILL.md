---
name: browser-checks
description: "Route UI checks: project screenshot scripts, agent-browser batch, or Playwright."
---

# Browser checks

Pick the route taking the fewest model turns:

| Job | Route |
|---|---|
| Repeated screenshot sweep (before/after edits) | Project script |
| Click-through exploration or visual diagnosis | agent-browser batch |
| Project browser suite | Playwright |

## Project script

1. Run an existing `package.json` screenshot script (such as `shots`).
2. Else write one: one browser, pages in parallel, one PNG each. Use project Playwright if present, or loop `agent-browser batch`, and add it to `package.json`.
3. Done when one command writes all screenshots.

## agent-browser

- If missing from `package.json`: `bun add -d agent-browser` (leave postinstall blocked, binary ships inside). Run `bunx agent-browser install` once per machine for Chrome.
- Run `bunx agent-browser`. Check `--help`, or `bunx agent-browser skills get core` (~38 KB) for login, tabs, and parallel sessions.
- One call per check:

  ```bash
  bunx agent-browser --session NAME batch --bail "open URL" "wait SELECTOR" "snapshot -i" "screenshot PATH" "close"
  ```

- Rotate `NAME` every run (`hero-1`, `hero-2`) and per parallel subagent. On 0.39.0, reusing a closed name stays on `about:blank` and writes blank screenshots while reporting success (until `vercel-labs/agent-browser#1837`).
- Wait for selector/text (`networkidle` only on quiet pages).
- Hang: run `bunx agent-browser doctor`.

## Playwright tests

Run the project command (such as `test:e2e`). Playwright owns the suite, while this skill covers ad-hoc checks.
