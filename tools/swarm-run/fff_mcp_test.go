package main

import (
	"bufio"
	"context"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"
)

func TestMain(m *testing.M) {
	if os.Getenv("SWARM_RUN_FAKE_FFF") == "1" {
		fakeFFF()
		return
	}
	os.Exit(m.Run())
}

func fakeFFF() {
	root := os.Args[len(os.Args)-1]
	in := bufio.NewScanner(os.Stdin)
	for in.Scan() {
		var req rpcRequest
		if json.Unmarshal(in.Bytes(), &req) != nil || len(req.ID) == 0 {
			continue
		}
		var result any = map[string]any{}
		switch req.Method {
		case "tools/list":
			result = map[string]any{"tools": []any{map[string]any{
				"name": "grep", "description": "d",
				"inputSchema": map[string]any{"type": "object", "properties": map[string]any{"query": map[string]any{"type": "string"}}, "required": []string{"query"}},
			}}}
		case "tools/call":
			var p mcpCallParams
			_ = json.Unmarshal(req.Params, &p)
			var args map[string]any
			_ = json.Unmarshal(p.Arguments, &args)
			text := fmt.Sprintf("%s pid=%d args=%s", root, os.Getpid(), p.Arguments)
			switch args["query"] {
			case "crash":
				os.Exit(1)
			case "hang":
				continue
			case "empty":
				text = "0 results (0 indexed)"
			}
			result = mcpToolResult{Content: []mcpTextContent{{Type: "text", Text: text}}}
		}
		raw, _ := encodeCompactJSON(rpcResponse{JSONRPC: "2.0", ID: req.ID, Result: result})
		_, _ = os.Stdout.Write(raw)
	}
}

func newFFFFixture(t *testing.T) (*fffServer, string, string) {
	t.Helper()
	t.Setenv("SWARM_RUN_FAKE_FFF", "1")
	home, err := filepath.EvalSymlinks(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	one, two := filepath.Join(home, "devv", "one"), filepath.Join(home, "devv", "two")
	for _, dir := range []string{filepath.Join(one, ".git"), filepath.Join(one, "src"), filepath.Join(two, ".jj")} {
		if err := os.MkdirAll(dir, 0o755); err != nil {
			t.Fatal(err)
		}
	}
	f := &fffServer{bin: os.Args[0], roots: repoResolver{home: home}, timeout: 5 * time.Second}
	t.Cleanup(f.close)
	return f, one, two
}

func callFFF(t *testing.T, f *fffServer, args map[string]any) (string, bool) {
	t.Helper()
	raw, err := json.Marshal(args)
	if err != nil {
		t.Fatal(err)
	}
	res := f.call(context.Background(), mcpCallParams{Name: "grep", Arguments: raw})
	return res.Content[0].Text, res.IsError
}

func TestFFFRoutesEachCallToItsRepo(t *testing.T) {
	f, one, two := newFFFFixture(t)
	var wg sync.WaitGroup
	var mu sync.Mutex
	pids := map[string]map[string]bool{one: {}, two: {}}
	for i := range 12 {
		root := []string{one, two}[i%2]
		wg.Add(1)
		go func() {
			defer wg.Done()
			got, isErr := callFFF(t, f, map[string]any{"repo": root, "query": "x"})
			if isErr || !strings.HasPrefix(got, root+" ") || strings.Contains(got, `"repo"`) {
				t.Errorf("repo %s: isError=%v %q", root, isErr, got)
				return
			}
			mu.Lock()
			defer mu.Unlock()
			pids[root][strings.Fields(got)[1]] = true
		}()
	}
	wg.Wait()
	if len(pids[one]) != 1 || len(pids[two]) != 1 {
		t.Errorf("expected one fff process per repo, got %v", pids)
	}
	if got, isErr := callFFF(t, f, map[string]any{"query": "x", "path": one + "/src"}); isErr || !strings.HasPrefix(got, one+" ") {
		t.Errorf("absolute path should select the repo, got isError=%v %q", isErr, got)
	}
}

func TestFFFReportsErrorsInsteadOfFalseZeros(t *testing.T) {
	f, one, _ := newFFFFixture(t)
	for name, args := range map[string]map[string]any{
		"no repo":       {"query": "x", "path": "src"},
		"root":          {"query": "x", "repo": "/"},
		"home":          {"query": "x", "repo": f.roots.home},
		"parent":        {"query": "x", "repo": filepath.Dir(one)},
		"subfolder":     {"query": "x", "repo": one + "/src"},
		"nothing found": {"query": "empty", "repo": one},
		"crash":         {"query": "crash", "repo": one},
	} {
		if got, isErr := callFFF(t, f, args); !isErr {
			t.Errorf("%s: expected an error, got %q", name, got)
		}
	}
	if got, isErr := callFFF(t, f, map[string]any{"repo": one, "query": "x"}); isErr {
		t.Errorf("expected a fresh process after the crash, got %q", got)
	}
	f.timeout = 200 * time.Millisecond
	start := time.Now()
	if got, isErr := callFFF(t, f, map[string]any{"repo": one, "query": "hang"}); !isErr || time.Since(start) > 3*time.Second {
		t.Errorf("expected a fast timeout, got isError=%v %q", isErr, got)
	}
}

func TestFFFCatalogRequiresRepo(t *testing.T) {
	f, _, _ := newFFFFixture(t)
	raw, err := json.Marshal(f.catalog())
	if err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{`"name":"grep"`, `"repo":{"description"`, `"required":["repo","query"]`} {
		if !strings.Contains(string(raw), want) {
			t.Errorf("missing %s in %s", want, raw)
		}
	}
}

func TestCodeServerRejectsBroadDefaultCwd(t *testing.T) {
	s := newCodeServer("/")
	for tool, args := range map[string]string{
		"code_query": `{"queries":[{"kind":"files","target":"x"}]}`,
		"code_edit":  `{"edits":[{"path":"x","create":"y"}]}`,
		"code_check": `{"commands":[{"command":"true"}]}`,
	} {
		res := s.dispatchTool(context.Background(), mcpCallParams{Name: tool, Arguments: json.RawMessage(args)})
		if !res.IsError || !strings.Contains(res.Content[0].Text, "pass cwd") {
			t.Errorf("%s: expected a missing cwd error, got %+v", tool, res)
		}
	}
}
