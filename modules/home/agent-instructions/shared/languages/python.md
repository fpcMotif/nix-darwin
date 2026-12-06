## Python

- Run Python through `uv` (`uv run script.py`, `uv sync`, `uv add PACKAGE`, `uv run pytest`). Use PEP 723 metadata for standalone script dependencies.
- Set `requires-python` in `pyproject.toml` and pin with `uv python pin VERSION`.
- In a project with `mise.toml`, run `mise exec -- uv ...`; if `uv check` is unrecognized, bump via `mise use uv@latest`.
- Save substantial Python as a `.py` file before execution; check with `ruff check --fix`, `ruff format`, and `uv check` (runs `ty`).
- Annotate public function parameters/returns; use `dataclass` or `TypedDict` over bare dicts; verify a small sample first.
