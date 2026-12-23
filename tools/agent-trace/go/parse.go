package main

import (
	"bufio"
	"bytes"
	"encoding/json"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"sync/atomic"
)

const maxScanTokenSize = 512 * 1024 * 1024

type ParseContext struct {
	Path    string
	Project string
	Line    int
}

type FileParseStats struct {
	Path      string `json:"path"`
	Project   string `json:"project"`
	Records   int    `json:"records"`
	Malformed int    `json:"malformed"`
}

type RecordVisitor func(*Record, ParseContext) error

func scanLines(path string, visit func(lineNo int, line []byte) error) error {
	file, err := os.Open(path)
	if err != nil {
		return err
	}
	defer file.Close()

	scanner := bufio.NewScanner(file)
	scanner.Buffer(make([]byte, 1024*1024), maxScanTokenSize)
	for lineNo := 1; scanner.Scan(); lineNo++ {
		line := scanner.Bytes()
		if len(bytes.TrimSpace(line)) == 0 {
			continue
		}
		if err := visit(lineNo, line); err != nil {
			return err
		}
	}
	if err := scanner.Err(); err != nil {
		return fmt.Errorf("scan %s: %w", path, err)
	}
	return nil
}

func ParseFile(path, project string, visit RecordVisitor) (FileParseStats, error) {
	stats := FileParseStats{Path: path, Project: project}
	err := scanLines(path, func(lineNo int, line []byte) error {
		record := &Record{}
		if err := json.Unmarshal(line, record); err != nil {
			stats.Malformed++
			return nil
		}
		stats.Records++
		return visit(record, ParseContext{Path: path, Project: project, Line: lineNo})
	})
	return stats, err
}

type Transcript struct {
	Path    string
	Project string
}

func parseInOrder[T any](files []Transcript, parse func(Transcript) (T, error), merge func(T)) error {
	type result struct {
		value T
		err   error
	}
	results := make([]chan result, len(files))
	for i := range results {
		results[i] = make(chan result, 1)
	}
	var next atomic.Int64
	for range min(runtime.GOMAXPROCS(0), len(files)) {
		go func() {
			for {
				i := int(next.Add(1)) - 1
				if i >= len(files) {
					return
				}
				value, err := parse(files[i])
				results[i] <- result{value, err}
			}
		}()
	}
	for _, ready := range results {
		parsed := <-ready
		if parsed.err != nil {
			return parsed.err
		}
		merge(parsed.value)
	}
	return nil
}

func ListTranscripts(root string) ([]Transcript, error) {
	root = expandPath(root)
	info, err := os.Stat(root)
	if err != nil {
		return nil, err
	}
	if !info.IsDir() {
		if strings.HasSuffix(info.Name(), ".jsonl") {
			return []Transcript{{Path: root, Project: filepath.Base(filepath.Dir(root))}}, nil
		}
		return nil, nil
	}

	root = filepath.Clean(root)
	rootIsProject := hasDirectJSONL(root)
	var files []Transcript
	err = filepath.WalkDir(root, func(path string, d fs.DirEntry, walkErr error) error {
		if walkErr != nil {
			return walkErr
		}
		if path == root {
			return nil
		}
		rel, err := filepath.Rel(root, path)
		if err != nil {
			return err
		}
		depth := pathDepth(rel)
		if d.IsDir() {
			return nil
		}
		if !strings.HasSuffix(d.Name(), ".jsonl") {
			return nil
		}
		project := filepath.Base(root)
		if !rootIsProject && depth >= 2 {
			project = strings.Split(rel, string(os.PathSeparator))[0]
		}
		files = append(files, Transcript{Path: path, Project: project})
		return nil
	})
	return files, err
}

func hasDirectJSONL(root string) bool {
	entries, err := os.ReadDir(root)
	if err != nil {
		return false
	}
	for _, entry := range entries {
		if !entry.IsDir() && strings.HasSuffix(entry.Name(), ".jsonl") {
			return true
		}
	}
	return false
}

func pathDepth(rel string) int {
	if rel == "." || rel == "" {
		return 0
	}
	return strings.Count(rel, string(os.PathSeparator)) + 1
}

func expandPath(path string) string {
	if path == "~" {
		if home, err := os.UserHomeDir(); err == nil {
			return home
		}
	}
	if strings.HasPrefix(path, "~/") {
		if home, err := os.UserHomeDir(); err == nil {
			return filepath.Join(home, path[2:])
		}
	}
	return path
}

func sessionIDFor(record *Record, path string) string {
	if record.SessionID != "" {
		return record.SessionID
	}
	base := filepath.Base(path)
	return strings.TrimSuffix(base, filepath.Ext(base))
}
