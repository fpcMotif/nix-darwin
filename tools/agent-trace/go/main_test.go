package main

import (
	"bytes"
	"encoding/json"
	"io"
	"os"
	"path/filepath"
	"testing"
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
