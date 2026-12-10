## Code quality

- **Direct**: Simplest direct code. Abstract on second real use.
- **Local**: Edit changed lines. Rewrite only when most lines change.
- **Match**: Follow local patterns. Confirm libraries first.
- **Name**: `GLOSSARY.md` domain names, never `data`/`result`/`temp`/`V2`/`New`. Replace old code and keep its name.
- **Comment**: Zero comments outside docs work (even doc comments). In docs work, state non-obvious constraints in <=3 lines, no history/dates.
- **Edge**: Validate edge inputs. Trust internal callers.
- **Oracle**: Derive tests from requirements, watch each fail first.
- **Secret**: Env vars only (`.env.schema` for Varlock), never hardcode secrets.

## Current-state integrity

- **Reconcile**: Update callers, tests, config, docs on contract changes.
- **Remove**: Delete dead code, unused deps, stale text in scope after checking entry points. Report out-of-scope contradictions.
- **Present**: Rewrite ADRs and `GLOSSARY.md` in place.
- **Distinguish**: Separate intended contract from observed behavior. Never weaken specs to excuse bugs.
