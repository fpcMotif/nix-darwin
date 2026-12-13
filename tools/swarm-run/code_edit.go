package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"sort"
	"strings"
	"time"
)

type EditHunk struct {
	Target      string `json:"target"`
	Replacement string `json:"replacement"`
	StartLine   int    `json:"start_line,omitempty"`
	EndLine     int    `json:"end_line,omitempty"`
	ReplaceAll  bool   `json:"replace_all,omitempty"`
}

type FileEdit struct {
	Path      string     `json:"path"`
	Hunks     []EditHunk `json:"hunks,omitempty"`
	Create    *string    `json:"create,omitempty"`
	Overwrite bool       `json:"overwrite,omitempty"`
}

type CodeEditSpec struct {
	Cwd             string     `json:"cwd,omitempty"`
	Edits           []FileEdit `json:"edits"`
	DryRun          bool       `json:"dry_run,omitempty"`
	BestEffort      bool       `json:"best_effort,omitempty"`
	Verify          string     `json:"verify,omitempty"`
	VerifyTimeoutMS int        `json:"verify_timeout_ms,omitempty"`
}

type FileEditResult struct {
	Path         string `json:"path"`
	Status       string `json:"status"`
	Replacements int    `json:"replacements"`
	Error        string `json:"error,omitempty"`
}

type EditVerifyReport struct {
	Command    string `json:"command"`
	Status     string `json:"status"`
	ExitCode   int    `json:"exit_code"`
	DurationMS int64  `json:"duration_ms"`
	Output     string `json:"output,omitempty"`
	Truncated  bool   `json:"truncated,omitempty"`
}

type CodeEditReport struct {
	Cwd      string            `json:"cwd"`
	Total    int               `json:"total"`
	Applied  int               `json:"applied"`
	Failed   int               `json:"failed"`
	DryRun   bool              `json:"dry_run,omitempty"`
	WallMS   int64             `json:"wall_ms"`
	Results  []FileEditResult  `json:"results"`
	Verify   *EditVerifyReport `json:"verify,omitempty"`
	Complete bool              `json:"complete"`
}

type stagedWrite struct {
	relPath      string
	absPath      string
	content      []byte
	mode         fs.FileMode
	replacements int
}

type spanMatch struct {
	start int
	end   int
	repl  string
}

func cmdCodeEdit(args []string) (bool, error) {
	var specInline string
	pos, seen, err := parseArgs(args, map[string]*string{
		"--spec": &specInline,
	})
	if err != nil {
		return false, err
	}
	raw, _, err := readSpecBytes(pos, specInline, seen["--spec"], "edit", "spec.json")
	if err != nil {
		return false, err
	}
	var spec CodeEditSpec
	if err := json.Unmarshal(raw, &spec); err != nil {
		return false, fmt.Errorf("parse edit spec: %w", err)
	}
	report, err := RunCodeEdit(context.Background(), spec)
	if err != nil {
		return false, err
	}
	if err := emitCompactJSON(report); err != nil {
		return false, err
	}
	return !report.Complete, nil
}

func RunCodeEdit(ctx context.Context, spec CodeEditSpec) (CodeEditReport, error) {
	if len(spec.Edits) == 0 {
		return CodeEditReport{}, fmt.Errorf("edit requires at least one entry in edits")
	}
	if len(spec.Edits) > 50 {
		return CodeEditReport{}, fmt.Errorf("edit accepts at most 50 file entries (got %d)", len(spec.Edits))
	}
	cwd := spec.Cwd
	if strings.TrimSpace(cwd) == "" {
		cwd = "."
	}
	absCwd, err := filepath.Abs(cwd)
	if err != nil {
		return CodeEditReport{}, fmt.Errorf("resolve cwd: %w", err)
	}
	if realCwd, err := filepath.EvalSymlinks(absCwd); err == nil {
		absCwd = realCwd
	}

	wallStart := time.Now()
	allowOutside := os.Getenv("SWARM_EDIT_ALLOW_OUTSIDE") == "1"
	seenPaths := make(map[string]struct{}, len(spec.Edits))
	results := make([]FileEditResult, len(spec.Edits))
	staged := make([]*stagedWrite, len(spec.Edits))
	anyFailed := false

	for i, fe := range spec.Edits {
		sw, ferr := stageFileEdit(absCwd, fe, allowOutside)
		if ferr != nil {
			anyFailed = true
			results[i] = FileEditResult{
				Path:   fe.Path,
				Status: "FAIL",
				Error:  ferr.Error(),
			}
			continue
		}
		if _, dup := seenPaths[sw.absPath]; dup {
			anyFailed = true
			results[i] = FileEditResult{
				Path:   fe.Path,
				Status: "FAIL",
				Error:  "duplicate target file in edits batch; merge hunks into one entry",
			}
			continue
		}
		seenPaths[sw.absPath] = struct{}{}
		staged[i] = sw
	}

	applied := 0
	failed := 0

	if anyFailed && !spec.BestEffort {
		for i := range results {
			if staged[i] != nil {
				results[i] = FileEditResult{
					Path:         spec.Edits[i].Path,
					Status:       "ABORTED",
					Replacements: staged[i].replacements,
				}
			} else {
				failed++
			}
		}
		return CodeEditReport{
			Cwd:      absCwd,
			Total:    len(spec.Edits),
			Applied:  0,
			Failed:   failed,
			DryRun:   spec.DryRun,
			WallMS:   time.Since(wallStart).Milliseconds(),
			Results:  results,
			Complete: false,
		}, nil
	}

	for i, sw := range staged {
		if sw == nil {
			failed++
			continue
		}
		if !spec.DryRun {
			if werr := writeAtomicFile(sw.absPath, sw.content, sw.mode); werr != nil {
				failed++
				results[i] = FileEditResult{
					Path:   spec.Edits[i].Path,
					Status: "FAIL",
					Error:  werr.Error(),
				}
				continue
			}
		}
		applied++
		status := "APPLIED"
		if spec.DryRun {
			status = "DRY_RUN"
		}
		results[i] = FileEditResult{
			Path:         spec.Edits[i].Path,
			Status:       status,
			Replacements: sw.replacements,
		}
	}

	var verifyRep *EditVerifyReport
	verifyOK := true
	if strings.TrimSpace(spec.Verify) != "" && !spec.DryRun && (applied > 0 || failed == 0) {
		vr := runInlineVerify(ctx, absCwd, spec.Verify, spec.VerifyTimeoutMS)
		verifyRep = &vr
		if vr.Status != "PASS" {
			verifyOK = false
		}
	}

	return CodeEditReport{
		Cwd:      absCwd,
		Total:    len(spec.Edits),
		Applied:  applied,
		Failed:   failed,
		DryRun:   spec.DryRun,
		WallMS:   time.Since(wallStart).Milliseconds(),
		Results:  results,
		Verify:   verifyRep,
		Complete: failed == 0 && verifyOK,
	}, nil
}

func resolveSafeEditPath(absCwd, reqPath string, allowOutside bool) (string, error) {
	trimmed := strings.TrimSpace(reqPath)
	if trimmed == "" {
		return "", fmt.Errorf("empty file path")
	}
	cand := resolvePath(absCwd, trimmed)
	cand = filepath.Clean(cand)

	parent := filepath.Dir(cand)
	if realParent, err := filepath.EvalSymlinks(parent); err == nil {
		cand = filepath.Join(realParent, filepath.Base(cand))
	}
	if realCand, err := filepath.EvalSymlinks(cand); err == nil {
		cand = realCand
	}

	if !allowOutside {
		rel, err := filepath.Rel(absCwd, cand)
		if err != nil || rel == ".." || strings.HasPrefix(rel, ".."+string(filepath.Separator)) {
			return "", fmt.Errorf("path %q escapes workspace cwd %q", reqPath, absCwd)
		}
		slashRel := filepath.ToSlash(rel)
		if slashRel == ".git" || strings.HasPrefix(slashRel, ".git/") ||
			slashRel == ".jj" || strings.HasPrefix(slashRel, ".jj/") {
			return "", fmt.Errorf("refusing to write VCS internal path %q", reqPath)
		}
	}
	return cand, nil
}

func stageFileEdit(absCwd string, fe FileEdit, allowOutside bool) (*stagedWrite, error) {
	absPath, err := resolveSafeEditPath(absCwd, fe.Path, allowOutside)
	if err != nil {
		return nil, err
	}
	if fe.Create != nil && len(fe.Hunks) > 0 {
		return nil, fmt.Errorf("%s: cannot set both create and hunks", fe.Path)
	}
	if fe.Create == nil && len(fe.Hunks) == 0 {
		return nil, fmt.Errorf("%s: must provide create or non-empty hunks", fe.Path)
	}

	if fe.Create != nil {
		if info, statErr := os.Stat(absPath); statErr == nil {
			if info.IsDir() {
				return nil, fmt.Errorf("%s is a directory", fe.Path)
			}
			if !fe.Overwrite {
				return nil, fmt.Errorf("%s already exists (set overwrite=true to replace)", fe.Path)
			}
			return &stagedWrite{
				relPath:      fe.Path,
				absPath:      absPath,
				content:      []byte(*fe.Create),
				mode:         info.Mode().Perm(),
				replacements: 1,
			}, nil
		}
		return &stagedWrite{
			relPath:      fe.Path,
			absPath:      absPath,
			content:      []byte(*fe.Create),
			mode:         0o644,
			replacements: 1,
		}, nil
	}

	info, err := os.Stat(absPath)
	if err != nil {
		return nil, fmt.Errorf("stat %s: %w", fe.Path, err)
	}
	if info.IsDir() {
		return nil, fmt.Errorf("%s is a directory", fe.Path)
	}
	origBytes, err := os.ReadFile(absPath)
	if err != nil {
		return nil, fmt.Errorf("read %s: %w", fe.Path, err)
	}
	orig := string(origBytes)
	useCRLF := strings.Contains(orig, "\r\n") && !strings.Contains(strings.ReplaceAll(orig, "\r\n", ""), "\n")

	lineStarts := computeLineOffsets(orig)
	var spans []spanMatch
	for hi, h := range fe.Hunks {
		if h.Target == "" {
			return nil, fmt.Errorf("%s hunk %d: empty target", fe.Path, hi+1)
		}
		target := h.Target
		repl := h.Replacement
		if useCRLF {
			if !strings.Contains(target, "\r\n") && strings.Contains(target, "\n") {
				target = strings.ReplaceAll(target, "\n", "\r\n")
			}
			if !strings.Contains(repl, "\r\n") && strings.Contains(repl, "\n") {
				repl = strings.ReplaceAll(repl, "\n", "\r\n")
			}
		}
		hSpans, herr := locateHunkSpans(orig, lineStarts, target, repl, h.StartLine, h.EndLine, h.ReplaceAll)
		if herr != nil {
			return nil, fmt.Errorf("%s hunk %d: %w", fe.Path, hi+1, herr)
		}
		spans = append(spans, hSpans...)
	}

	sort.Slice(spans, func(i, j int) bool {
		if spans[i].start != spans[j].start {
			return spans[i].start < spans[j].start
		}
		return spans[i].end < spans[j].end
	})
	for i := 1; i < len(spans); i++ {
		if spans[i].start < spans[i-1].end {
			return nil, fmt.Errorf("%s: overlapping hunks at byte offset %d", fe.Path, spans[i].start)
		}
	}

	var out strings.Builder
	out.Grow(len(orig))
	cursor := 0
	for _, sp := range spans {
		out.WriteString(orig[cursor:sp.start])
		out.WriteString(sp.repl)
		cursor = sp.end
	}
	out.WriteString(orig[cursor:])

	return &stagedWrite{
		relPath:      fe.Path,
		absPath:      absPath,
		content:      []byte(out.String()),
		mode:         info.Mode().Perm(),
		replacements: len(spans),
	}, nil
}

func computeLineOffsets(s string) []int {
	starts := []int{0}
	for i := 0; i < len(s); i++ {
		if s[i] == '\n' && i+1 <= len(s) {
			starts = append(starts, i+1)
		}
	}
	return starts
}

func locateHunkSpans(orig string, lineStarts []int, target, repl string, startLine, endLine int, replaceAll bool) ([]spanMatch, error) {
	searchLo := 0
	searchHi := len(orig)
	bounded := startLine > 0 || endLine > 0
	if bounded {
		totalLines := len(lineStarts)
		sl := startLine
		if sl <= 0 {
			sl = 1
		}
		el := endLine
		if el <= 0 || el > totalLines {
			el = totalLines
		}
		if sl > totalLines || sl > el {
			return nil, fmt.Errorf("invalid line bounds %d..%d (file has %d lines)", startLine, endLine, totalLines)
		}
		searchLo = lineStarts[sl-1]
		if el < totalLines {
			searchHi = lineStarts[el]
		}
	}

	matches := findAllOccurrences(orig[searchLo:searchHi], target, searchLo)
	if len(matches) == 0 && bounded {
		allMatches := findAllOccurrences(orig, target, 0)
		if len(allMatches) == 1 {
			hitLine := lineNumberAt(lineStarts, allMatches[0])
			refLine := startLine
			if refLine <= 0 {
				refLine = endLine
			}
			diff := hitLine - refLine
			if diff < 0 {
				diff = -diff
			}
			if diff <= 50 {
				matches = allMatches
			}
		}
	}

	if len(matches) == 0 {
		return nil, fmt.Errorf("target not found")
	}
	if len(matches) > 1 && !replaceAll {
		return nil, fmt.Errorf("target matched %d locations (include more context, set start_line/end_line, or set replace_all=true)", len(matches))
	}

	spans := make([]spanMatch, len(matches))
	for i, pos := range matches {
		spans[i] = spanMatch{
			start: pos,
			end:   pos + len(target),
			repl:  repl,
		}
	}
	return spans, nil
}

func findAllOccurrences(haystack, needle string, baseOffset int) []int {
	var out []int
	off := 0
	for {
		idx := strings.Index(haystack[off:], needle)
		if idx < 0 {
			break
		}
		pos := off + idx
		out = append(out, baseOffset+pos)
		off = pos + len(needle)
	}
	return out
}

func lineNumberAt(lineStarts []int, byteOffset int) int {
	idx := sort.Search(len(lineStarts), func(i int) bool {
		return lineStarts[i] > byteOffset
	})
	if idx <= 0 {
		return 1
	}
	return idx
}

func writeAtomicFile(absPath string, content []byte, mode fs.FileMode) error {
	dir := filepath.Dir(absPath)
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return fmt.Errorf("mkdir %s: %w", dir, err)
	}
	tmp, err := os.CreateTemp(dir, ".swarm-edit-*")
	if err != nil {
		return fmt.Errorf("create temp in %s: %w", dir, err)
	}
	tmpName := tmp.Name()
	ok := false
	defer func() {
		if !ok {
			_ = os.Remove(tmpName)
		}
	}()
	if _, err := tmp.Write(content); err != nil {
		_ = tmp.Close()
		return fmt.Errorf("write temp: %w", err)
	}
	if err := tmp.Chmod(mode); err != nil {
		_ = tmp.Close()
		return fmt.Errorf("chmod temp: %w", err)
	}
	if err := tmp.Close(); err != nil {
		return fmt.Errorf("close temp: %w", err)
	}
	if err := os.Rename(tmpName, absPath); err != nil {
		return fmt.Errorf("rename %s: %w", absPath, err)
	}
	ok = true
	return nil
}

func runInlineVerify(ctx context.Context, absCwd, command string, timeoutMS int) EditVerifyReport {
	if timeoutMS <= 0 {
		timeoutMS = 45000
	}
	if timeoutMS > 150000 {
		timeoutMS = 150000
	}
	tmpLog, err := os.CreateTemp("", "swarm-verify-*.log")
	if err != nil {
		return EditVerifyReport{
			Command:  command,
			Status:   "FAIL",
			ExitCode: -1,
			Output:   err.Error(),
		}
	}
	logPath := tmpLog.Name()
	_ = tmpLog.Close()
	defer func() { _ = os.Remove(logPath) }()

	var env map[string]string
	if os.Getenv("CI") == "" {
		env = map[string]string{"CI": "1"}
	}
	start := time.Now()
	runErr := runShellCmd(ctx, command, absCwd, env, timeoutMS, logPath, false)
	durMS := time.Since(start).Milliseconds()

	raw, _ := os.ReadFile(logPath)
	cleaned := ansiEscapeRe.ReplaceAll(raw, nil)
	if runErr == nil {
		preview, trunc := compactPassPreview(cleaned)
		return EditVerifyReport{
			Command:    command,
			Status:     "PASS",
			ExitCode:   0,
			DurationMS: durMS,
			Output:     preview,
			Truncated:  trunc,
		}
	}

	exitCode := -1
	var exitErr *exec.ExitError
	if errors.As(runErr, &exitErr) {
		exitCode = exitErr.ExitCode()
	}
	preview, trunc := buildOutputPreview(cleaned, 6000)
	if preview == "" {
		preview = runErr.Error()
	}
	return EditVerifyReport{
		Command:    command,
		Status:     "FAIL",
		ExitCode:   exitCode,
		DurationMS: durMS,
		Output:     preview,
		Truncated:  trunc,
	}
}
