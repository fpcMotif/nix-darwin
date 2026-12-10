## JavaScript and TypeScript

- Use `bun`/`bunx` (`pnpm` only if required), `bun check -b` (`bun check FILE`), `bun fmt`, `bun lint [--type-aware]`, `tsrs --lsp --stdio` (`tsrs` for `tsc`).
- Confirm deps/lockfiles first. Prefer named exports. Treat untrusted input as `unknown` and narrow at runtime (no `any`/`!`). Handle every promise (`Promise.all` for independent work). Derive React state during render, use effects only for external sync.
