## Go

- Format `gofumpt -w`, lint `golangci-lint run ./...`, test `go test ./...`.
- Pass `context.Context` first on blocking/I/O functions.
- Wrap errors with context (`fmt.Errorf("load config: %w", err)`).
- Keep functions synchronous so callers control goroutines and stop conditions.
