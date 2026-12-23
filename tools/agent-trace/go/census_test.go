package main

import (
	"bytes"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func readTestFile(t *testing.T, path string) string {
	t.Helper()
	data, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	return string(data)
}

func TestHookCensusMatchesSavedReport(t *testing.T) {
	t.Setenv("HOME", "/home/u")
	fixture := filepath.Join("testdata", "hook-census")
	root := filepath.Join(t.TempDir(), "projects")
	if err := os.CopyFS(root, os.DirFS(filepath.Join(fixture, "projects"))); err != nil {
		t.Fatal(err)
	}
	out := t.TempDir()
	printed := captureStdout(t, func() error {
		return run([]string{"--root", root, "hook-census", "--since", "2026-11-10", "--until", "2026-11-11", "--out", out})
	})
	for _, name := range []string{"summary.json", "representative.jsonl"} {
		want := readTestFile(t, filepath.Join(fixture, name))
		if got := readTestFile(t, filepath.Join(out, name)); got != want {
			t.Errorf("%s changed:\n%s", name, got)
		}
	}
	if printed != readTestFile(t, filepath.Join(fixture, "summary.json")) {
		t.Errorf("printed summary differs from the saved one:\n%s", printed)
	}
}

func TestHookCensusComparesWithBaseline(t *testing.T) {
	baseline := filepath.Join(t.TempDir(), "baseline.json")
	saved := `{"populations":{"all":{"bash":40}},"deny_to_next":{"median_s":5.0},"denials":{"by_rule":{"old-hook":{"old.rule":3}}}}`
	if err := os.WriteFile(baseline, []byte(saved), 0o644); err != nil {
		t.Fatal(err)
	}
	var out bytes.Buffer
	summary := readTestFile(t, filepath.Join("testdata", "hook-census", "summary.json"))
	if err := compareCensus(&out, baseline, []byte(summary)); err != nil {
		t.Fatal(err)
	}
	rows := make(map[string]bool)
	for line := range strings.Lines(out.String()) {
		rows[strings.Join(strings.Fields(line), " ")] = true
	}
	for _, want := range []string{
		"metric baseline now",
		"bash calls 40 106",
		"median deny->next s 5.0 4.5",
		"loops None 1",
		"old.rule 3 0",
		"search.umbrella 0 1",
	} {
		if !rows[want] {
			t.Errorf("missing row %q in:\n%s", want, out.String())
		}
	}
}

func TestHookCensusRejectsBadDates(t *testing.T) {
	for _, flag := range []string{"--since", "--until"} {
		if err := run([]string{"--root", t.TempDir(), "hook-census", flag, "last week"}); err == nil {
			t.Errorf("expected an error for a bad %s", flag)
		}
	}
}
