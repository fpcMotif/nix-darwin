package main

import (
	"bytes"
	"context"
	"encoding/json"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestCodeQueryBatchAndBudget(t *testing.T) {
	dir := t.TempDir()
	goSrc := strings.Join([]string{
		"package sample",
		"",
		"type Engine struct {",
		"\tName string",
		"}",
		"",
		"func (e *Engine) RunTask(id int) error {",
		"\treturn nil",
		"}",
		"",
		"func HelperAlpha() string {",
		"\treturn \"alpha_token_42\"",
		"}",
	}, "\n") + "\n"
	if err := os.WriteFile(filepath.Join(dir, "engine.go"), []byte(goSrc), 0o644); err != nil {
		t.Fatal(err)
	}

	rep, err := RunCodeQuery(context.Background(), CodeQuerySpec{
		Cwd:      dir,
		MaxBytes: 4096,
		Queries: []CodeQueryItem{
			{ID: "out", Kind: "outline", Paths: []string{"engine.go"}},
			{ID: "txt", Kind: "text", Target: "alpha_token_42"},
			{ID: "fls", Kind: "files", Target: "engine"},
		},
	})
	if err != nil {
		t.Fatalf("RunCodeQuery error: %v", err)
	}
	if rep.Total != 3 || len(rep.Results) != 3 {
		t.Fatalf("unexpected total=%d results=%d", rep.Total, len(rep.Results))
	}
	if !strings.Contains(rep.Results[0].Output, "RunTask") || !strings.Contains(rep.Results[0].Output, "[L7-9]") || !strings.Contains(rep.Results[0].Output, "type Engine") {
		t.Fatalf("expected Go AST outline ranges, got: %s", rep.Results[0].Output)
	}
	if !strings.Contains(rep.Results[1].Output, "alpha_token_42") {
		t.Fatalf("expected text match, got: %s", rep.Results[1].Output)
	}
	if !strings.Contains(rep.Results[2].Output, "engine.go") {
		t.Fatalf("expected file match, got: %s", rep.Results[2].Output)
	}

	raw, err := encodeCompactJSON(rep)
	if err != nil {
		t.Fatal(err)
	}
	if len(raw) > 4096 {
		t.Fatalf("report exceeded budget: %d > 4096", len(raw))
	}
}

func TestCodeEditAtomicAndVerify(t *testing.T) {
	dir := t.TempDir()
	f1 := filepath.Join(dir, "a.go")
	if err := os.WriteFile(f1, []byte("package a\n\nconst Version = 1\nconst Label = \"old\"\n"), 0o644); err != nil {
		t.Fatal(err)
	}

	failRep, err := RunCodeEdit(context.Background(), CodeEditSpec{
		Cwd: dir,
		Edits: []FileEdit{
			{Path: "a.go", Hunks: []EditHunk{{Target: "const Version = 1", Replacement: "const Version = 2"}}},
			{Path: "missing.go", Hunks: []EditHunk{{Target: "nope", Replacement: "x"}}},
		},
	})
	if err != nil {
		t.Fatal(err)
	}
	if failRep.Complete || failRep.Applied != 0 {
		t.Fatalf("expected atomic abort, got %+v", failRep)
	}
	afterAbort, _ := os.ReadFile(f1)
	if !strings.Contains(string(afterAbort), "const Version = 1") {
		t.Fatalf("file mutated despite atomic abort: %s", string(afterAbort))
	}

	escapeRep, err := RunCodeEdit(context.Background(), CodeEditSpec{
		Cwd: dir,
		Edits: []FileEdit{
			{Path: "../outside.txt", Create: strPtr("bad")},
		},
	})
	if err != nil {
		t.Fatal(err)
	}
	if escapeRep.Complete || escapeRep.Failed != 1 {
		t.Fatalf("expected workspace escape rejection, got %+v", escapeRep)
	}

	okRep, err := RunCodeEdit(context.Background(), CodeEditSpec{
		Cwd: dir,
		Edits: []FileEdit{
			{
				Path: "a.go",
				Hunks: []EditHunk{
					{Target: "const Version = 1", Replacement: "const Version = 2"},
					{Target: "const Label = \"old\"", Replacement: "const Label = \"new\""},
				},
			},
			{
				Path:   "b.txt",
				Create: strPtr("created ok\n"),
			},
		},
		Verify: "grep -q 'Version = 2' a.go && test -f b.txt",
	})
	if err != nil {
		t.Fatal(err)
	}
	if !okRep.Complete || okRep.Applied != 2 || okRep.Verify == nil || okRep.Verify.Status != "PASS" {
		t.Fatalf("expected edit+verify pass, got %+v (verify=%+v)", okRep, okRep.Verify)
	}
}

func TestMCPStdioRoundTrip(t *testing.T) {
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "hello.go"), []byte("package main\nfunc Greet() string { return \"hi\" }\n"), 0o644); err != nil {
		t.Fatal(err)
	}

	input := strings.Join([]string{
		`{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","rootUri":"file://` + dir + `"}}`,
		`{"jsonrpc":"2.0","method":"notifications/initialized"}`,
		`{"jsonrpc":"2.0","id":2,"method":"tools/list"}`,
		`{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"code_query","arguments":{"queries":[{"kind":"outline","paths":["hello.go"]}]}}}`,
		`{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"code_check","arguments":{"commands":[{"id":"echo","command":"printf 'line1\nline2\nok\n'"}]}}}`,
	}, "\n") + "\n"

	var out bytes.Buffer
	srv := &mcpServer{defaultCwd: dir}
	if err := srv.serve(context.Background(), strings.NewReader(input), &out); err != nil {
		t.Fatalf("mcp serve failed: %v", err)
	}

	lines := strings.Split(strings.TrimSpace(out.String()), "\n")
	if len(lines) != 4 {
		t.Fatalf("expected 4 JSON-RPC responses, got %d:\n%s", len(lines), out.String())
	}
	var toolResp rpcResponse
	if err := json.Unmarshal([]byte(lines[2]), &toolResp); err != nil {
		t.Fatal(err)
	}
	rawRes, _ := json.Marshal(toolResp.Result)
	if !strings.Contains(string(rawRes), "func Greet") {
		t.Fatalf("expected outline in MCP tool response, got: %s", string(rawRes))
	}
}

func strPtr(s string) *string { return &s }
