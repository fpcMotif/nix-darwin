## Python

- Use `uv` (`uv run script.py`, `uv sync`, `uv add PKG`, `uv run pytest`, PEP 723 for scripts). Set `requires-python` and pin via `uv python pin`.
- In `mise.toml` repos, run `mise exec -- uv ...` (bump via `mise use uv@latest` if `uv check` fails).
- Save substantial code as `.py`, run `ruff check --fix`, `ruff format`, `uv check` (`ty`). Annotate public APIs, prefer `dataclass`/`TypedDict`, test small samples first.
