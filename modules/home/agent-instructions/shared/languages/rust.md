## Rust

- Use `mbx` (`mbx build`, `mbx test --workspace`, `mbx clippy --all-targets -- -D warnings`) for shared Cargo caches. Diagnose via `mbx explain`/`doctor`, `mbx gc --dry-run` before `mbx gc`.
- Use `thiserror` enums in libs, `anyhow` + `.context(...)` in apps. Return errors outside tests (`expect("reason")` only on invariants).
