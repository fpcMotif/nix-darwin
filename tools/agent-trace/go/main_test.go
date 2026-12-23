package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"testing"
	"time"
)

func captureStdout(t *testing.T, fn func() error) string {
	t.Helper()
	orig := os.Stdout
	r, w, err := os.Pipe()
	if err != nil {
		t.Fatalf("pipe: %v", err)
	}
	os.Stdout = w
	runErr := fn()
	_ = w.Close()
	os.Stdout = orig
	var buf bytes.Buffer
	_, _ = io.Copy(&buf, r)
	_ = r.Close()
	if runErr != nil {
		t.Fatalf("run: %v", runErr)
	}
	return buf.String()
}

func TestStatsDeduplicatesCallUsageAndPreservesRecordTypes(t *testing.T) {
	dir := t.TempDir()
	proj := filepath.Join(dir, "-Users-test-proj")
	if err := os.MkdirAll(proj, 0o755); err != nil {
		t.Fatal(err)
	}
	jsonl := "" +
		`{"type":"repl-mode","sessionId":"s1"}` + "\n" +
		`{"type":"api-request-route","sessionId":"s1"}` + "\n" +
		`{"type":"","sessionId":"s1"}` + "\n" +
		`{"type":"assistant","sessionId":"s1","requestId":"req_1","message":{"id":"msg_1","model":"claude-opus-5-5","role":"assistant","content":[{"type":"thinking"}],"usage":{"input_tokens":100,"output_tokens":10,"cache_read_input_tokens":5000,"cache_creation_input_tokens":200}}}` + "\n" +
		`{"type":"assistant","sessionId":"s1","requestId":"req_1","message":{"id":"msg_1","model":"claude-opus-5-5","role":"assistant","content":[{"type":"tool_use","id":"tu1","name":"Bash"}],"usage":{"input_tokens":100,"output_tokens":45,"cache_read_input_tokens":5000,"cache_creation_input_tokens":200}}}` + "\n" +
		`{"type":"assistant","sessionId":"s1","requestId":"req_2","message":{"id":"msg_2","model":"claude-opus-5-5","role":"assistant","content":[{"type":"text"}],"usage":{"input_tokens":20,"output_tokens":30,"cache_read_input_tokens":6000,"cache_creation_input_tokens":0}}}` + "\n" +
		`{"type":"assistant","sessionId":"s1","message":{"model":"<synthetic>","role":"assistant","content":[{"type":"text"}],"usage":{"input_tokens":5,"output_tokens":7}}}` + "\n"

	if err := os.WriteFile(filepath.Join(proj, "s1.jsonl"), []byte(jsonl), 0o644); err != nil {
		t.Fatal(err)
	}

	out := captureStdout(t, func() error {
		return RunStats(dir, "json")
	})

	var got StatsAggregate
	if err := json.Unmarshal([]byte(out), &got); err != nil {
		t.Fatalf("unmarshal stats: %v\n%s", err, out)
	}
	if got.Calls != 2 {
		t.Fatalf("expected 2 deduplicated calls, got %d", got.Calls)
	}
	if got.Tokens.Input != 125 || got.Tokens.Output != 82 || got.Tokens.CacheRead != 11000 || got.Tokens.CacheCreation != 200 {
		t.Fatalf("unexpected deduplicated tokens: %+v", got.Tokens)
	}
	if got.Models["claude-opus-5-5"] != 2 {
		t.Fatalf("expected claude-opus-5-5 count 2, got %d", got.Models["claude-opus-5-5"])
	}
	if got.Models["<synthetic>"] != 1 {
		t.Fatalf("expected <synthetic> count 1, got %d", got.Models["<synthetic>"])
	}
	if got.RecordsByType["repl-mode"] != 1 || got.RecordsByType["api-request-route"] != 1 || got.RecordsByType["other"] != 1 {
		t.Fatalf("unexpected record type buckets: %+v", got.RecordsByType)
	}
	projStats := got.Projects["-Users-test-proj"]
	if projStats == nil || projStats.Calls != 2 || projStats.Tokens != got.Tokens {
		t.Fatalf("unexpected project stats: %+v", projStats)
	}
}

func writeProject(t *testing.T, files map[string]string) string {
	t.Helper()
	root := t.TempDir()
	for name, body := range files {
		path := filepath.Join(root, "-p", name)
		if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(body), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	return root
}

func TestStatsMergeCallsSharedBetweenFiles(t *testing.T) {
	call := func(model, usage string) string {
		return `{"type":"assistant","sessionId":"s1","message":{"id":"m1","model":"` + model + `","usage":` + usage + `}}` + "\n"
	}
	root := writeProject(t, map[string]string{
		"a.jsonl": call("first", `{"input_tokens":5,"output_tokens":1}`),
		"b.jsonl": call("second", `{"input_tokens":3,"output_tokens":9}`) + "{broken\n",
	})
	var got StatsAggregate
	out := captureStdout(t, func() error { return RunStats(root, "json") })
	if err := json.Unmarshal([]byte(out), &got); err != nil {
		t.Fatal(err)
	}
	if got.Files != 2 || got.Sessions != 1 || got.Calls != 1 || got.Malformed != 1 {
		t.Fatalf("unexpected totals: %+v", got)
	}
	if got.Tokens != (TokenTotals{Input: 5, Output: 9}) {
		t.Fatalf("unexpected tokens: %+v", got.Tokens)
	}
	if len(got.Models) != 1 || got.Models["first"] != 1 {
		t.Fatalf("the first file should name the model, got %+v", got.Models)
	}
}

func TestPromptsKeepTheEarliestFile(t *testing.T) {
	typed := func(text string) string {
		return `{"type":"user","sessionId":"typed","message":{"content":"` + text + `"}}` + "\n"
	}
	queued := func(text string) string {
		return `{"type":"queue-operation","operation":"enqueue","sessionId":"queued","content":"` + text + `"}` + "\n"
	}
	root := writeProject(t, map[string]string{
		"a.jsonl": typed("typed in a") + typed("later in a") + queued("queued in a") + queued("later in a"),
		"b.jsonl": typed("typed in b") + queued("queued in b"),
	})
	var rows []PromptRow
	out := captureStdout(t, func() error { return RunPrompts(root, "json", PromptOptions{}) })
	if err := json.Unmarshal([]byte(out), &rows); err != nil {
		t.Fatal(err)
	}
	if len(rows) != 2 || rows[0].Prompt != "queued in a" || rows[1].Prompt != "typed in a" {
		t.Fatalf("unexpected prompts: %+v", rows)
	}
}

func TestParseInOrderMergesInFileOrder(t *testing.T) {
	files := make([]Transcript, 40)
	for i := range files {
		files[i].Path = strconv.Itoa(i)
	}
	parse := func(file Transcript) (string, error) {
		if file.Path == "0" {
			time.Sleep(50 * time.Millisecond)
		}
		return file.Path, nil
	}
	var merged []Transcript
	err := parseInOrder(files, parse, func(path string) { merged = append(merged, Transcript{Path: path}) })
	if err != nil || !slices.Equal(merged, files) {
		t.Fatalf("got %v, error %v", merged, err)
	}
}

func TestParseInOrderStopsAtTheFirstFailedFile(t *testing.T) {
	files := []Transcript{{Path: "a"}, {Path: "bad"}, {Path: "c"}}
	failure := errors.New("unreadable")
	parse := func(file Transcript) (string, error) {
		if file.Path == "bad" {
			return "", failure
		}
		return file.Path, nil
	}
	var merged []string
	err := parseInOrder(files, parse, func(path string) { merged = append(merged, path) })
	if !errors.Is(err, failure) || !slices.Equal(merged, []string{"a"}) {
		t.Fatalf("got %v, error %v", merged, err)
	}
}

func TestPromptsSkipsSyntheticEvents(t *testing.T) {
	dir := t.TempDir()
	proj := filepath.Join(dir, "-Users-test-proj")
	if err := os.MkdirAll(proj, 0o755); err != nil {
		t.Fatal(err)
	}
	jsonl := "" +
		`{"type":"queue-operation","operation":"enqueue","sessionId":"s1","timestamp":"2026-12-16T01:00:00Z","content":"<event kind=\"repl-eval\" status=\"settled\"></event>"}` + "\n" +
		`{"type":"queue-operation","operation":"enqueue","sessionId":"s1","timestamp":"2026-12-16T01:00:01Z","content":"<task-notification><status>done</status></task-notification>"}` + "\n" +
		`{"type":"user","sessionId":"s1","timestamp":"2026-12-16T01:00:02Z","message":{"role":"user","content":"<local-command-caveat>ignore</local-command-caveat>"}}` + "\n" +
		`{"type":"user","sessionId":"s1","timestamp":"2026-12-16T01:00:03Z","message":{"role":"user","content":"fix the token double counting bug"}}` + "\n"

	if err := os.WriteFile(filepath.Join(proj, "s1.jsonl"), []byte(jsonl), 0o644); err != nil {
		t.Fatal(err)
	}

	out := captureStdout(t, func() error {
		return RunPrompts(dir, "json", PromptOptions{})
	})

	var rows []PromptRow
	if err := json.Unmarshal([]byte(out), &rows); err != nil {
		t.Fatalf("unmarshal prompts: %v\n%s", err, out)
	}
	if len(rows) != 1 {
		t.Fatalf("expected 1 prompt row, got %d", len(rows))
	}
	if rows[0].Source != "user" || rows[0].Prompt != "fix the token double counting bug" {
		t.Fatalf("unexpected prompt row: %+v", rows[0])
	}
}
