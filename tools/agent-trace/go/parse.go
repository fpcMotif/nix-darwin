package main

import (
	"bufio"
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"runtime/debug"
	"strings"
	"sync/atomic"
	"syscall"
)

const (
	maxScanTokenSize = 512 * 1024 * 1024
	mapWindow        = 4 * 1024 * 1024
)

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

type lineScan struct {
	path   string
	visit  func(lineNo int, line []byte) error
	lineNo int
	used   int
}

func scanLines(path string, visit func(lineNo int, line []byte) error) error {
	file, err := os.Open(path)
	if err != nil {
		return err
	}
	defer file.Close()

	scan := lineScan{path: path, visit: visit}
	at, done, err := scan.mapped(file, mapWindow)
	if err != nil || done {
		return err
	}
	if _, err := file.Seek(at, io.SeekStart); err != nil {
		return fmt.Errorf("scan %s: %w", path, err)
	}
	return scan.stream(file)
}

func (s *lineScan) mapped(file *os.File, window int64) (at int64, done bool, err error) {
	info, err := file.Stat()
	if err != nil || !info.Mode().IsRegular() {
		return 0, false, nil
	}
	size := info.Size()
	page := int64(os.Getpagesize())
	span := window
	for at < size {
		base := at - at%page
		length := min(size-base, span)
		data, err := syscall.Mmap(int(file.Fd()), base, int(length), syscall.PROT_READ, syscall.MAP_SHARED)
		if err != nil {
			return at, false, nil
		}
		chunk := data[at-base:]
		intact, err := s.window(chunk, base+length == size)
		used := s.used
		_ = syscall.Munmap(data)
		if err != nil {
			return at, false, err
		}
		if !intact {
			return at + int64(used), false, nil
		}
		if used == 0 {
			if len(chunk) >= maxScanTokenSize {
				return at, false, fmt.Errorf("scan %s: %w", s.path, bufio.ErrTooLong)
			}
			span *= 2
			continue
		}
		at += int64(used)
		span = window
	}
	return at, true, nil
}

func (s *lineScan) window(chunk []byte, last bool) (intact bool, err error) {
	s.used = 0
	defer debug.SetPanicOnFault(debug.SetPanicOnFault(true))
	defer func() {
		fault := recover()
		if fault == nil {
			return
		}
		if _, moved := fault.(interface{ Addr() uintptr }); !moved {
			panic(fault)
		}
		intact, err = false, nil
	}()
	if !last {
		chunk = chunk[:bytes.LastIndexByte(chunk, '\n')+1]
	}
	return true, s.lines(chunk)
}

func (s *lineScan) lines(chunk []byte) error {
	for s.used < len(chunk) {
		line := chunk[s.used:]
		next := len(chunk)
		if cut := bytes.IndexByte(line, '\n'); cut >= 0 {
			line, next = line[:cut], s.used+cut+1
		}
		if len(line) >= maxScanTokenSize {
			return fmt.Errorf("scan %s: %w", s.path, bufio.ErrTooLong)
		}
		if n := len(line); n > 0 && line[n-1] == '\r' {
			line = line[:n-1]
		}
		if len(bytes.TrimSpace(line)) > 0 {
			if err := s.visit(s.lineNo+1, line); err != nil {
				return err
			}
		}
		s.lineNo++
		s.used = next
	}
	return nil
}

func (s *lineScan) stream(file io.Reader) error {
	scanner := bufio.NewScanner(file)
	scanner.Buffer(make([]byte, 1024*1024), maxScanTokenSize)
	for scanner.Scan() {
		s.lineNo++
		line := scanner.Bytes()
		if len(bytes.TrimSpace(line)) == 0 {
			continue
		}
		if err := s.visit(s.lineNo, line); err != nil {
			return err
		}
	}
	if err := scanner.Err(); err != nil {
		return fmt.Errorf("scan %s: %w", s.path, err)
	}
	return nil
}

func ParseFile(path, project string, keys readKeys, visit RecordVisitor) (FileParseStats, error) {
	stats := FileParseStats{Path: path, Project: project}
	long := blanker{keys: keys}
	err := scanLines(path, func(lineNo int, line []byte) error {
		record := &Record{}
		if err := json.Unmarshal(long.cut(line), record); err != nil {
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
