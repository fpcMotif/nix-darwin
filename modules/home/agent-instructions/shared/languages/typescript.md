## JavaScript and TypeScript

- Use `bun` / `bunx` (`pnpm` only when required by the repo), `bun check -b` (`bun check FILE` for one file), `bun fmt`, and `bun lint [--type-aware]`.
- Where a script or CI step must run TypeScript's compiler directly, use `tsrs` (LSP: `tsrs --lsp --stdio`).
- Confirm a dependency and lockfile before adding a library.
- Use named exports (default export only when required by a framework).
- Type untrusted input as `unknown` and narrow with runtime checks instead of `any` or `!`.
- Await, return, or handle every promise; launch independent requests with `Promise.all`.
- In React, derive values during render; use effects only to sync external systems.
