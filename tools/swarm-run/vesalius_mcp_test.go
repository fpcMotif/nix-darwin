package main

import (
	"bytes"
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

func newVesaliusFixture(t *testing.T, script string) (*vesaliusServer, string) {
	t.Helper()
	home, err := filepath.EvalSymlinks(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	repo := filepath.Join(home, "devv", "app")
	for _, dir := range []string{filepath.Join(repo, ".git"), filepath.Join(repo, "src")} {
		if err := os.MkdirAll(dir, 0o755); err != nil {
			t.Fatal(err)
		}
	}
	bin := filepath.Join(home, "fake-vesalius")
	if err := os.WriteFile(bin, []byte("#!/bin/sh\n"+script+"\n"), 0o755); err != nil {
		t.Fatal(err)
	}
	return &vesaliusServer{bin: bin, roots: repoResolver{home: home}, timeout: 5 * time.Second}, repo
}

func callVesalius(t *testing.T, v *vesaliusServer, tool string, args map[string]any) (string, bool) {
	t.Helper()
	raw, err := json.Marshal(args)
	if err != nil {
		t.Fatal(err)
	}
	res := v.call(context.Background(), mcpCallParams{Name: tool, Arguments: raw})
	return res.Content[0].Text, res.IsError
}

func TestVesaliusRepoResolution(t *testing.T) {
	v, repo := newVesaliusFixture(t, `printf '%s|' "$@"`)
	want := "--repo=" + repo + "|--quiet|"
	for name, tc := range map[string]struct {
		tool string
		args map[string]any
		want string
	}{
		"root":          {"usages", map[string]any{"repo": repo, "target": "src/a.ts", "change": "rename"}, "usages|src/a.ts|--change=rename|" + want},
		"subfolder":     {"outline", map[string]any{"repo": repo + "/src", "target": "a.ts"}, "outline|a.ts|" + want},
		"file alias":    {"outline", map[string]any{"repo": repo, "file": "src/a.ts"}, "outline|src/a.ts|" + want},
		"from target":   {"outline", map[string]any{"target": repo + "/src/a.ts"}, "outline|" + repo + "/src/a.ts|" + want},
		"no target":     {"architecture", map[string]any{"repo": repo, "focus": "src"}, "architecture|--v2|--focus=src|" + want},
		"feature words": {"feature_map", map[string]any{"repo": repo, "question": "where is auth"}, "feature-map|where is auth|" + want},
	} {
		got, isErr := callVesalius(t, v, tc.tool, tc.args)
		if isErr || got != tc.want {
			t.Errorf("%s: isError=%v got %q want %q", name, isErr, got, tc.want)
		}
	}
	for name, args := range map[string]map[string]any{
		"relative target without repo": {"target": "src/a.ts"},
		"filesystem root":              {"repo": "/", "target": "src/a.ts"},
		"home":                         {"repo": v.roots.home, "target": "src/a.ts"},
		"above home":                   {"repo": filepath.Dir(v.roots.home), "target": "src/a.ts"},
		"folder of checkouts":          {"repo": filepath.Dir(repo), "target": "src/a.ts"},
		"missing folder":               {"repo": repo + "/nope", "target": "src/a.ts"},
		"missing target":               {"repo": repo},
		"flag as target":               {"repo": repo, "target": "--full"},
	} {
		if got, isErr := callVesalius(t, v, "usages", args); !isErr {
			t.Errorf("%s: expected an error, got %q", name, got)
		}
	}
}

func TestVesaliusFailureAndTimeout(t *testing.T) {
	v, repo := newVesaliusFixture(t, `echo "error: Nothing matches" >&2; exit 1`)
	if got, isErr := callVesalius(t, v, "usages", map[string]any{"repo": repo, "target": "x"}); !isErr || got != "error: Nothing matches" {
		t.Fatalf("expected the CLI error, got isError=%v %q", isErr, got)
	}
	slow, slowRepo := newVesaliusFixture(t, "exec sleep 10")
	slow.timeout = 200 * time.Millisecond
	start := time.Now()
	got, isErr := callVesalius(t, slow, "usages", map[string]any{"repo": slowRepo, "target": "x"})
	if !isErr || !strings.Contains(got, "no answer") || time.Since(start) > 3*time.Second {
		t.Fatalf("expected a fast timeout, got isError=%v %q after %s", isErr, got, time.Since(start))
	}
}

func TestVesaliusBatchSharesRefreshAndRunsInParallel(t *testing.T) {
	const calls = 8
	v, repo := newVesaliusFixture(t, `case "$*" in
  *--no-refresh*) echo "$2" >>"$0.parallel"
    i=0
    while [ "$(wc -l <"$0.parallel")" -lt 6 ]; do
      i=$((i + 1))
      [ "$i" -gt 60 ] && exit 1
      sleep 0.05
    done ;;
  *) echo "$2" >>"$0.refresh"; sleep 0.3 ;;
esac
echo "ok $2"`)
	var input strings.Builder
	input.WriteString(`{"jsonrpc":"2.0","id":100,"method":"initialize","params":{}}` + "\n")
	for i := 1; i <= calls; i++ {
		fmt.Fprintf(&input, `{"jsonrpc":"2.0","id":%d,"method":"tools/call","params":{"name":"usages","arguments":{"repo":%q,"target":"t%d"}}}`+"\n", i, repo, i)
	}
	var out bytes.Buffer
	if err := v.server().serve(context.Background(), strings.NewReader(input.String()), &out); err != nil {
		t.Fatal(err)
	}
	if first, _, _ := strings.Cut(out.String(), "\n"); !strings.Contains(first, `"name":"vesalius"`) {
		t.Fatalf("unexpected initialize response: %s", first)
	}
	for i := 1; i <= calls; i++ {
		if want := fmt.Sprintf(`"id":%d,"result":{"content":[{"type":"text","text":"ok t%d"}]}`, i, i); !strings.Contains(out.String(), want) {
			t.Errorf("missing %s in:\n%s", want, out.String())
		}
	}
	refreshes, err := os.ReadFile(v.bin + ".refresh")
	if err != nil {
		t.Fatal(err)
	}
	if n := bytes.Count(refreshes, []byte("\n")); n != 2 {
		t.Errorf("expected 2 refreshes for the batch, got %d", n)
	}
	callVesalius(t, v, "usages", map[string]any{"repo": repo, "target": "later"})
	refreshes, _ = os.ReadFile(v.bin + ".refresh")
	if !bytes.Contains(refreshes, []byte("later\n")) {
		t.Errorf("a later call must refresh again, got %q", refreshes)
	}
}

func TestVesaliusHungBatchFailsWithinOneTimeout(t *testing.T) {
	v, repo := newVesaliusFixture(t, "exec sleep 10")
	v.timeout = 300 * time.Millisecond
	start := time.Now()
	var wg sync.WaitGroup
	for range 6 {
		wg.Add(1)
		go func() {
			defer wg.Done()
			if got, isErr := callVesalius(t, v, "usages", map[string]any{"repo": repo, "target": "x"}); !isErr {
				t.Errorf("expected a timeout, got %q", got)
			}
		}()
	}
	wg.Wait()
	if took := time.Since(start); took > 1500*time.Millisecond {
		t.Fatalf("a hung batch took %s", took)
	}
}
