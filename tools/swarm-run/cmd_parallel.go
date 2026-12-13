package main

import (
	"context"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"sync"
	"time"
	"unicode/utf8"
)

var ansiEscapeRe = regexp.MustCompile(`\x1b\[[0-9;]*[a-zA-Z]`)

type CmdItem struct {
	ID      string
	Command string
}

type CmdResult struct {
	ID         string `json:"id"`
	Status     string `json:"status"`
	ExitCode   int    `json:"exit_code"`
	DurationMS int64  `json:"duration_ms"`
	Preview    string `json:"preview"`
	Truncated  bool   `json:"truncated"`
	LogFile    string `json:"log_file"`
	Error      string `json:"error"`
}

type CmdSummary struct {
	Total          int         `json:"total"`
	Passed         int         `json:"passed"`
	Failed         int         `json:"failed"`
	CompletenessOK bool        `json:"completeness_ok"`
	WallMS         int64       `json:"wall_ms"`
	SumTaskMS      int64       `json:"sum_task_ms"`
	Speedup        float64     `json:"speedup"`
	Results        []CmdResult `json:"results"`
}

type cmdParallelOptions struct {
	Concurrency    int
	TimeoutMS      int
	MaxOutputBytes int
	OutDir         string
	Named          bool
	Compact        bool
	Cwd            string
}

func cmdParallel(args []string) (bool, error) {
	var concStr, timeoutStr, maxOutStr, outDir, cwd string
	var named, compact bool
	pos, seen, err := parseArgsWithBools(
		args,
		map[string]*string{
			"--concurrency":      &concStr,
			"--timeout-ms":       &timeoutStr,
			"--max-output-bytes": &maxOutStr,
			"--out-dir":          &outDir,
			"--cwd":              &cwd,
		},
		map[string]*bool{
			"--named":   &named,
			"--compact": &compact,
		},
	)
	if err != nil {
		return false, err
	}
	if len(pos) == 0 {
		return false, fmt.Errorf("cmd requires at least one command")
	}

	opts := cmdParallelOptions{
		Concurrency:    defaultConcurrency(),
		MaxOutputBytes: 2048,
		OutDir:         outDir,
		Named:          named,
		Compact:        compact,
		Cwd:            cwd,
	}
	if seen["--concurrency"] {
		opts.Concurrency, err = parsePositiveInt(concStr, "--concurrency")
		if err != nil {
			return false, err
		}
	}
	if seen["--timeout-ms"] {
		opts.TimeoutMS, err = parseNonNegInt(timeoutStr, "--timeout-ms")
		if err != nil {
			return false, err
		}
	}
	if seen["--max-output-bytes"] {
		opts.MaxOutputBytes, err = parseNonNegInt(maxOutStr, "--max-output-bytes")
		if err != nil {
			return false, err
		}
	}

	items, err := parseCmdItems(pos, opts.Named)
	if err != nil {
		return false, err
	}
	summary, err := RunCmdParallel(context.Background(), items, opts)
	if err != nil {
		return false, err
	}
	if err := emitCompactJSON(summary); err != nil {
		return false, err
	}
	return !summary.CompletenessOK || summary.Failed != 0, nil
}

func parseCmdItems(pos []string, named bool) ([]CmdItem, error) {
	items := make([]CmdItem, len(pos))
	seenID := make(map[string]struct{}, len(pos))
	for i, raw := range pos {
		id := fmt.Sprintf("c%d", i+1)
		command := raw
		if named {
			if idx := strings.IndexByte(raw, '='); idx >= 0 {
				id = strings.TrimSpace(raw[:idx])
				command = raw[idx+1:]
				if id == "" || strings.TrimSpace(command) == "" {
					return nil, fmt.Errorf("invalid named command %q: empty id or command", raw)
				}
			}
		}
		if strings.TrimSpace(command) == "" {
			return nil, fmt.Errorf("command %q is empty", id)
		}
		if _, dup := seenID[id]; dup {
			return nil, fmt.Errorf("duplicate command id %q", id)
		}
		seenID[id] = struct{}{}
		items[i] = CmdItem{ID: id, Command: command}
	}
	return items, nil
}

func buildOutputPreview(raw []byte, maxBytes int) (string, bool) {
	trimmed := strings.TrimSpace(string(raw))
	if len(trimmed) <= maxBytes {
		return trimmed, false
	}
	if maxBytes <= 0 {
		return "", true
	}
	headLen := maxBytes / 2
	tailLen := maxBytes - headLen
	for headLen > 0 && !utf8.RuneStart(trimmed[headLen]) {
		headLen--
	}
	tailStart := len(trimmed) - tailLen
	if tailStart < headLen {
		tailStart = headLen
	}
	for tailStart < len(trimmed) && !utf8.RuneStart(trimmed[tailStart]) {
		tailStart++
	}
	omitted := tailStart - headLen
	preview := trimmed[:headLen] + fmt.Sprintf("\n...[truncated %d bytes]...\n", omitted) + trimmed[tailStart:]
	return preview, true
}

func RunCmdParallel(ctx context.Context, items []CmdItem, opts cmdParallelOptions) (CmdSummary, error) {
	if len(items) == 0 {
		return CmdSummary{}, fmt.Errorf("cmd requires at least one command")
	}
	concurrency := opts.Concurrency
	if concurrency <= 0 {
		concurrency = defaultConcurrency()
	}
	if concurrency > len(items) {
		concurrency = len(items)
	}
	maxOutputBytes := opts.MaxOutputBytes
	if maxOutputBytes < 0 {
		maxOutputBytes = 2048
	}

	outDir, _, err := prepareOutDir(opts.OutDir)
	if err != nil {
		return CmdSummary{}, err
	}

	results := make([]CmdResult, len(items))
	durNS := make([]int64, len(items))
	jobs := make(chan int, len(items))
	for i := range items {
		jobs <- i
	}
	close(jobs)

	wallStart := time.Now()
	var wg sync.WaitGroup
	for w := 0; w < concurrency; w++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for idx := range jobs {
				item := items[idx]
				logPath := filepath.Join(outDir, safeFilename(item.ID)+".log")
				var env map[string]string
				if opts.Compact && os.Getenv("CI") == "" {
					env = map[string]string{"CI": "1"}
				}
				start := time.Now()
				runErr := runShellCmd(ctx, item.Command, opts.Cwd, env, opts.TimeoutMS, logPath, false)
				elapsed := time.Since(start)
				durNS[idx] = elapsed.Nanoseconds()

				preview := ""
				truncated := false
				if raw, readErr := os.ReadFile(logPath); readErr == nil {
					cleaned := raw
					if opts.Compact {
						cleaned = ansiEscapeRe.ReplaceAll(raw, nil)
					}
					if opts.Compact && runErr == nil {
						preview, truncated = compactPassPreview(cleaned)
					} else {
						preview, truncated = buildOutputPreview(cleaned, maxOutputBytes)
					}
				}

				res := CmdResult{
					ID:         item.ID,
					Status:     "PASS",
					ExitCode:   0,
					DurationMS: elapsed.Milliseconds(),
					Preview:    preview,
					Truncated:  truncated,
					LogFile:    logPath,
					Error:      "",
				}
				if runErr != nil {
					res.Status = "FAIL"
					res.Error = runErr.Error()
					var exitErr *exec.ExitError
					if errors.As(runErr, &exitErr) {
						res.ExitCode = exitErr.ExitCode()
					} else {
						res.ExitCode = -1
					}
				}
				results[idx] = res
			}
		}()
	}
	wg.Wait()
	wallDur := time.Since(wallStart)

	var passedCount, failedCount int
	var sumTaskMS, sumTaskNS int64
	for i, r := range results {
		sumTaskMS += r.DurationMS
		sumTaskNS += durNS[i]
		if r.Status == "PASS" {
			passedCount++
		} else {
			failedCount++
		}
	}

	summary := CmdSummary{
		Total:          len(items),
		Passed:         passedCount,
		Failed:         failedCount,
		CompletenessOK: failedCount == 0,
		WallMS:         wallDur.Milliseconds(),
		SumTaskMS:      sumTaskMS,
		Speedup:        computeSpeedup(sumTaskNS, wallDur.Nanoseconds()),
		Results:        results,
	}
	if opts.Compact {
		fitCmdSummaryMaxBytes(&summary, 8800)
	}
	return summary, nil
}

func compactPassPreview(raw []byte) (string, bool) {
	trimmed := strings.TrimSpace(string(raw))
	if trimmed == "" {
		return "", false
	}
	lines := strings.Split(trimmed, "\n")
	last := strings.TrimSpace(lines[len(lines)-1])
	truncated := len(lines) > 1
	if len(last) > 120 {
		keep := 120
		for keep > 0 && !utf8.RuneStart(last[keep]) {
			keep--
		}
		last = last[:keep] + "..."
		truncated = true
	}
	if len(lines) > 1 {
		return fmt.Sprintf("(%d lines) %s", len(lines), last), true
	}
	return last, truncated
}

func fitCmdSummaryMaxBytes(summary *CmdSummary, maxBytes int) {
	if maxBytes <= 0 {
		return
	}
	for {
		b, err := encodeCompactJSON(summary)
		if err != nil || len(b) <= maxBytes {
			return
		}
		maxIdx := -1
		maxLen := 0
		for i := range summary.Results {
			if len(summary.Results[i].Preview) > maxLen {
				maxLen = len(summary.Results[i].Preview)
				maxIdx = i
			}
		}
		if maxIdx < 0 || maxLen == 0 {
			return
		}
		if maxLen <= 64 {
			summary.Results[maxIdx].Preview = ""
			summary.Results[maxIdx].Truncated = true
		} else {
			p, _ := buildOutputPreview([]byte(summary.Results[maxIdx].Preview), maxLen/2)
			summary.Results[maxIdx].Preview = p
			summary.Results[maxIdx].Truncated = true
		}
	}
}
