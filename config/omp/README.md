# OMP model routing

Nix activation reconciles routing in `~/.omp/agent/config.yml` from `modules/shared/agent-model-routing.nix` (preserving other settings and backing up `config.yml.before-nix-routing` once), and installs `--config` presets in `~/.config/agent-routing/`.

## Commands

- Normal preset: `omp --config ~/.config/agent-routing/omp.yml`
- Economy preset: `omp --config ~/.config/agent-routing/omp-economy.yml` (Luna general, 4 tasks, no advisor)
- Inspect global routing: `omp config get modelRoles --json` (reads global settings, not session preset resolution)

## Subscription limits and fallback

- Normal preset uses a 10% reserve fallback (`Astra -> Luna`; `Luna` and `Sol` have no fallback; exhausted `Sol` waits or stops).
- All GPT-6 roles (`Astra`, `Sol`, `Luna`) share one `openai-codex` allowance; check `omp usage --redact` and `omp models openai-codex` after login.
- OMP's reserve check is not a billing boundary: ChatGPT credits can still be consumed after included allowance ends unless automatic purchases are disabled.
