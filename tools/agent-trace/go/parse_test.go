package main

import (
	"fmt"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
)

func scanned(t *testing.T, path string, scan func(*lineScan, *os.File) error) []string {
	t.Helper()
	file, err := os.Open(path)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		if err := file.Close(); err != nil {
			t.Error(err)
		}
	})
	var got []string
	s := lineScan{path: path, visit: func(lineNo int, line []byte) error {
		got = append(got, fmt.Sprintf("%d:%s", lineNo, line))
		return nil
	}}
	if err := scan(&s, file); err != nil {
		t.Fatal(err)
	}
	return got
}

func TestMappedScanMatchesStreamScan(t *testing.T) {
	page := os.Getpagesize()
	wide := strings.Repeat("y", 3*page)
	contents := map[string]string{
		"empty file":                 "",
		"one line, no newline":       "a",
		"blank and space-only lines": "a\n\n  \t\nb\n",
		"carriage returns":           "a\r\nb\r\n\r\nc\r",
		"only newlines":              "\n\n\n",
		"line wider than the window": "a\n" + wide + "\nb\n",
		"wide last line":             "a\n" + wide,
		"many windows":               strings.Repeat("line of text\n", 3*page),
		"newline on the window edge": strings.Repeat("x", page-1) + "\nb\n" + strings.Repeat("x", page-3) + "\r\nc",
	}
	for name, content := range contents {
		t.Run(name, func(t *testing.T) {
			path := filepath.Join(t.TempDir(), "t.jsonl")
			if err := os.WriteFile(path, []byte(content), 0o644); err != nil {
				t.Fatal(err)
			}
			want := scanned(t, path, func(s *lineScan, file *os.File) error { return s.stream(file) })
			got := scanned(t, path, func(s *lineScan, file *os.File) error {
				at, done, err := s.mapped(file, int64(page))
				if err == nil && !done {
					t.Fatalf("mapped scan stopped at byte %d", at)
				}
				return err
			})
			if !slices.Equal(got, want) {
				t.Fatalf("mapped scan saw %d lines, stream scan saw %d", len(got), len(want))
			}
			var whole []string
			err := scanLines(path, func(lineNo int, line []byte) error {
				whole = append(whole, fmt.Sprintf("%d:%s", lineNo, line))
				return nil
			})
			if err != nil || !slices.Equal(whole, want) {
				t.Fatalf("scanLines saw %d lines (err %v), stream scan saw %d", len(whole), err, len(want))
			}
		})
	}
}

func TestScanLinesSurvivesAFileThatShrinks(t *testing.T) {
	page := os.Getpagesize()
	total := 20 * page / 100
	path := filepath.Join(t.TempDir(), "t.jsonl")
	if err := os.WriteFile(path, []byte(strings.Repeat(strings.Repeat("z", 99)+"\n", total)), 0o644); err != nil {
		t.Fatal(err)
	}
	visited := 0
	err := scanLines(path, func(int, []byte) error {
		if visited == 0 {
			if err := os.Truncate(path, int64(page)); err != nil {
				return err
			}
		}
		visited++
		return nil
	})
	if err != nil {
		t.Fatal(err)
	}
	if visited == 0 || visited >= total {
		t.Fatalf("visited %d of %d lines after the file shrank to one page", visited, total)
	}
}
