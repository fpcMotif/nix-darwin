## Rust

- Run Cargo through `mbx` (`mbx build`, `mbx test --workspace`, `mbx clippy --all-targets -- -D warnings`); `mbx` shares compiled artifacts across checkouts.
- For a slow build or cache miss, run `mbx explain` or `mbx doctor`. Run `mbx gc --dry-run` before `mbx gc`.
- In a library, define errors as `thiserror` enums. In an application, use `anyhow` and add `.context(...)` where an error crosses a boundary.
- Outside tests, return an error instead of calling `unwrap`. Use `expect("reason")` only where an invariant guarantees success.
