# CLAUDE.md (Claude adapter)

## Claude

- **Ask box**: In the desktop app, call `wrap_up` before the report. Set `ask` to item 1 of What I need from you as one question, `actions` to its answers, and `blocked` when work stops. With nothing pending, omit `ask` and `actions`. The report, with its What I need from you section, follows the call.
- **PR bar**: The desktop app does not see a pull request that `jj pr` opens. After `jj pr` leaves a PR open, call `mcp__ccd_pr__bind_pr` with the printed URL. The app then watches its CI.
- **JJ handoff**: In a `.jj` workspace, Git has no current branch, so the app's Commit and Create PR actions do not fit. In `wrap_up`, offer a reply button such as "Land it". On a yes, load the `jj` skill, write the `-F` body with the `pr` skill, and run `jj pr`. Put the `Co-Authored-By` trailer in `-m` and the "Generated with" footer in the `-F` body, because `jj pr` adds neither.
- **Reset**: When a task ends or the context grows large, suggest `/clear` over `/compact`. A hook hands the next session this transcript's path, so nothing is summarized away.
- **Chat figures**: In chat, draw a flow as ASCII boxes and arrows in a `text` block, like so:

  ```text
  ┌──────┐   ┌───────┐   ┌──────┐
  │ Edit │──▶│ Build │──▶│ Test │
  └──────┘   └───────┘   └──────┘
  ```

## Tools

Hooks enforce these routes. Use the right form the first time.

- **Packages**: Use bun/bunx for JavaScript, pnpm when required, uv for Python, and mbx for Rust.
- **Search**: Ask vesalius who uses a symbol and where a feature lives. Ask fff for a file name or text. Ask codedb for a symbol or a call path. Scoped `rg` proves a count or an absence.
- **Land**: In a `.jj` workspace, use `jj` and land with `jj pr`.
