# Per-project LSP overrides

Drop one of these files as `.lsp.json` at project root to override `~/.claude/lsp.json` (Nix-managed in `~/nix-config/modules/home/lsp.nix`). Codex honors project `.codex/config.toml` with `[lsp.servers.*]`. Note: global TypeScript LSP in `modules/shared/codex-lsp.nix` now defaults to `tsrs --lsp --stdio`; these templates still pin `tsc --lsp` + `oxlint --lsp`.

| Template | Stack | When |
|---|---|---|
| [`ts-effect.lsp.json`](./ts-effect.lsp.json) | tsc + oxlint | TypeScript + Effect-TS |
| [`vite-react.lsp.json`](./vite-react.lsp.json) | tsc + oxlint + tailwindcss | Vite + React |
| [`rust-nightly.lsp.json`](./rust-nightly.lsp.json) | rust-analyzer | Rust |
| [`python-strict.lsp.json`](./python-strict.lsp.json) | basedpyright + ruff | Python |
| [`go-modules.lsp.json`](./go-modules.lsp.json) | gopls | Multi-module Go |
| [`devshell.flake.nix`](./devshell.flake.nix) | All pinned | Per-project Nix devShell |
| [`neovim.lua`](./neovim.lua) | nvim-lspconfig | Neovim |
| [`mcp-bridge.json`](./mcp-bridge.json) | mcp-language-server | Claude Desktop / Codex App |

- Use `extensionToLanguage` (runtime rejects `fileTypes`, `rootMarkers`, `restartOnCrash`, `maxRestarts`).
- Mark linters `"isLinter": true` so hover/definitions stay on the typechecker.
- `typescript-lsp@claude-plugins-official` is already disabled declaratively in `modules/home/claude.nix`.
