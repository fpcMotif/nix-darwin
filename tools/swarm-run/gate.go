package main

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

type GateSliceSpec struct {
	ID            string   `json:"id"`
	Workspace     string   `json:"workspace"`
	OwnedGlobs    []string `json:"owned_globs"`
	RequiredFiles []string `json:"required_files"`
	VerifyCmd     string   `json:"verify_cmd"`
}

type GateSpec struct {
	Repo    string          `json:"repo"`
	BaseRev string          `json:"base_rev"`
	Slices  []GateSliceSpec `json:"slices"`
}

type GateSliceResult struct {
	ID              string   `json:"id"`
	Status          string   `json:"status"`
	Workspace       string   `json:"workspace"`
	ChangedFiles    []string `json:"changed_files"`
	OutOfScopeFiles []string `json:"out_of_scope_files"`
	MissingFiles    []string `json:"missing_files"`
	VerifyOK        bool     `json:"verify_ok"`
	Error           string   `json:"error"`
}

type GateSummary struct {
	Total          int               `json:"total"`
	Passed         int               `json:"passed"`
	Failed         int               `json:"failed"`
	CompletenessOK bool              `json:"completeness_ok"`
	DisjointOK     bool              `json:"disjoint_ok"`
	Overlaps       []string          `json:"overlaps"`
	WallMS         int64             `json:"wall_ms"`
	Speedup        float64           `json:"speedup"`
	Slices         []GateSliceResult `json:"slices"`
}

type gateOptions struct {
	Concurrency int
	OutDir      string
}

func cmdGate(args []string) (bool, error) {
	var concStr, outDir, specJSON string
	pos, seen, err := parseArgs(args, map[string]*string{
		"--concurrency": &concStr,
		"--out-dir":     &outDir,
		"--spec":        &specJSON,
	})
	if err != nil {
		return false, err
	}
	raw, source, err := readSpecBytes(pos, specJSON, seen["--spec"], "gate", "spec.json")
	if err != nil {
		return false, err
	}
	concurrency := defaultConcurrency()
	if seen["--concurrency"] {
		concurrency, err = parsePositiveInt(concStr, "--concurrency")
		if err != nil {
			return false, err
		}
	}
	spec, err := parseGateSpecBytes(raw, source)
	if err != nil {
		return false, err
	}
	summary, err := RunGate(context.Background(), spec, gateOptions{
		Concurrency: concurrency,
		OutDir:      outDir,
	})
	if err != nil {
		return false, err
	}
	if err := emitCompactJSON(summary); err != nil {
		return false, err
	}
	return !summary.CompletenessOK || !summary.DisjointOK || summary.Failed > 0, nil
}

func parseGateSpecBytes(data []byte, source string) (GateSpec, error) {
	var spec GateSpec
	if err := json.Unmarshal(data, &spec); err != nil {
		return GateSpec{}, fmt.Errorf("parse %s: %w", source, err)
	}
	return spec, nil
}

func LoadGateSpec(path string) (GateSpec, error) {
	data, source, err := readPathOrStdin(path)
	if err != nil {
		return GateSpec{}, err
	}
	return parseGateSpecBytes(data, source)
}

func normalizeRelPath(p string) string {
	p = filepath.ToSlash(strings.TrimSpace(p))
	for strings.HasPrefix(p, "./") {
		p = p[2:]
	}
	return p
}

func matchGlobParts(patParts, pathParts []string) bool {
	for len(patParts) > 0 {
		if patParts[0] == "**" {
			for len(patParts) > 1 && patParts[1] == "**" {
				patParts = patParts[1:]
			}
			if len(patParts) == 1 {
				return true
			}
			for i := 0; i <= len(pathParts); i++ {
				if matchGlobParts(patParts[1:], pathParts[i:]) {
					return true
				}
			}
			return false
		}
		if len(pathParts) == 0 {
			return false
		}
		ok, err := filepath.Match(patParts[0], pathParts[0])
		if err != nil || !ok {
			return false
		}
		patParts = patParts[1:]
		pathParts = pathParts[1:]
	}
	return len(pathParts) == 0
}

func matchOwnedGlob(pattern, file string) bool {
	pattern = normalizeRelPath(pattern)
	file = normalizeRelPath(file)
	if pattern == "" || file == "" {
		return false
	}
	if pattern == "**" || pattern == file {
		return true
	}
	if strings.HasSuffix(pattern, "/**") {
		prefix := strings.TrimSuffix(pattern, "/**")
		if !strings.ContainsAny(prefix, "*?[") {
			return file == prefix || strings.HasPrefix(file, prefix+"/")
		}
	}
	if !strings.Contains(pattern, "**") {
		if ok, err := filepath.Match(pattern, file); err == nil && ok {
			return true
		}
	}
	return matchGlobParts(strings.Split(pattern, "/"), strings.Split(file, "/"))
}

func matchesAnyGlob(globs []string, file string) bool {
	for _, g := range globs {
		if matchOwnedGlob(g, file) {
			return true
		}
	}
	return false
}

func runGateCmdCapture(ctx context.Context, cwd, bin string, args ...string) (string, error) {
	runCtx, cancel := context.WithTimeout(ctx, 10*time.Second)
	defer cancel()
	cmd := exec.CommandContext(runCtx, bin, args...)
	cmd.Dir = cwd
	var stdout, stderr bytes.Buffer
	cmd.Stdout = &stdout
	cmd.Stderr = &stderr
	if err := cmd.Run(); err != nil {
		msg := strings.TrimSpace(stderr.String())
		if msg == "" {
			msg = err.Error()
		}
		return "", fmt.Errorf("%s %s: %s", bin, strings.Join(args, " "), msg)
	}
	return stdout.String(), nil
}

func sortedUniquePaths(paths []string) []string {
	seen := make(map[string]struct{}, len(paths))
	out := make([]string, 0, len(paths))
	for _, raw := range paths {
		p := normalizeRelPath(raw)
		if p == "" {
			continue
		}
		if _, ok := seen[p]; ok {
			continue
		}
		seen[p] = struct{}{}
		out = append(out, p)
	}
	sort.Strings(out)
	return out
}

func splitNonEmptyLines(s string) []string {
	var lines []string
	for _, line := range strings.Split(s, "\n") {
		trimmed := strings.TrimSpace(line)
		if trimmed != "" {
			lines = append(lines, trimmed)
		}
	}
	return lines
}

func unquoteGitPath(raw string) string {
	s := strings.TrimSpace(raw)
	if strings.HasPrefix(s, `"`) && strings.HasSuffix(s, `"`) {
		if unquoted, err := strconv.Unquote(s); err == nil {
			return unquoted
		}
	}
	return s
}

func parseGitStatusPaths(out string) []string {
	var paths []string
	for _, rawLine := range strings.Split(out, "\n") {
		line := strings.TrimRight(rawLine, "\r")
		if len(line) < 4 {
			continue
		}
		rest := line[3:]
		if idx := strings.Index(rest, " -> "); idx >= 0 {
			paths = append(paths, unquoteGitPath(rest[:idx]), unquoteGitPath(rest[idx+4:]))
		} else {
			paths = append(paths, unquoteGitPath(rest))
		}
	}
	return paths
}

func listWorkspaceChangedFiles(ctx context.Context, ws, baseRev string) ([]string, error) {
	if pathExists(filepath.Join(ws, ".jj")) {
		rev := strings.TrimSpace(baseRev)
		if rev == "" {
			rev = "@-"
		}
		wsNameOut, _ := runGateCmdCapture(ctx, ws, "jj", "--no-pager", "--color=never", "-R", ws, "workspace", "list", "-T", `if(target.current_working_copy(), name, "")`)
		wsName := strings.TrimSpace(wsNameOut)
		if wsName != "" {
			revset := fmt.Sprintf(`(::"%s"@ ~ ::%s) ~ empty()`, strings.ReplaceAll(wsName, `"`, `\"`), rev)
			if out, err := runGateCmdCapture(ctx, ws, "jj", "--no-pager", "--color=never", "-R", ws, "diff", "--name-only", "-r", revset); err == nil {
				return sortedUniquePaths(splitNonEmptyLines(out)), nil
			}
		}
		out, err := runGateCmdCapture(ctx, ws, "jj", "--no-pager", "--color=never", "-R", ws, "diff", "--name-only", "--from", rev, "--to", "@")
		if err != nil {
			return []string{}, err
		}
		return sortedUniquePaths(splitNonEmptyLines(out)), nil
	}

	if pathExists(filepath.Join(ws, ".git")) {
		var all []string
		rev := strings.TrimSpace(baseRev)
		if rev == "" {
			if _, err := runGateCmdCapture(ctx, ws, "git", "-C", ws, "rev-parse", "--verify", "HEAD"); err == nil {
				rev = "HEAD"
			}
		}
		if rev != "" {
			diffOut, err := runGateCmdCapture(ctx, ws, "git", "-C", ws, "diff", "--name-only", rev+"..HEAD")
			if err != nil {
				return []string{}, err
			}
			all = append(all, splitNonEmptyLines(diffOut)...)
		}
		statusOut, err := runGateCmdCapture(ctx, ws, "git", "-C", ws, "status", "--porcelain", "-uall")
		if err != nil {
			return []string{}, err
		}
		all = append(all, parseGitStatusPaths(statusOut)...)
		return sortedUniquePaths(all), nil
	}

	return []string{}, fmt.Errorf("no .jj or .git repository found in %s", ws)
}

func verifyGateSlice(ctx context.Context, slice GateSliceSpec, repo, baseRev, outDir string) (GateSliceResult, int64) {
	start := time.Now()
	ws := resolvePath(repo, slice.Workspace)
	if ws == "" {
		ws = repo
	}
	res := GateSliceResult{
		ID:              slice.ID,
		Status:          "PASS",
		Workspace:       ws,
		ChangedFiles:    []string{},
		OutOfScopeFiles: []string{},
		MissingFiles:    []string{},
		VerifyOK:        true,
		Error:           "",
	}

	if ws == "" {
		res.Status = "FAIL"
		res.VerifyOK = false
		res.Error = "empty workspace path"
		return res, time.Since(start).Nanoseconds()
	}

	info, err := os.Stat(ws)
	if err != nil || !info.IsDir() {
		res.Status = "FAIL"
		res.VerifyOK = false
		res.Error = fmt.Sprintf("workspace does not exist: %s", ws)
		for _, rf := range slice.RequiredFiles {
			if rf != "" {
				res.MissingFiles = append(res.MissingFiles, rf)
			}
		}
		return res, time.Since(start).Nanoseconds()
	}

	var errParts []string

	changed, diffErr := listWorkspaceChangedFiles(ctx, ws, baseRev)
	if diffErr != nil {
		errParts = append(errParts, diffErr.Error())
	} else {
		res.ChangedFiles = changed
		for _, f := range changed {
			if !matchesAnyGlob(slice.OwnedGlobs, f) {
				res.OutOfScopeFiles = append(res.OutOfScopeFiles, f)
			}
		}
		if len(res.OutOfScopeFiles) > 0 {
			errParts = append(errParts, fmt.Sprintf("out_of_scope_files: %s", strings.Join(res.OutOfScopeFiles, ", ")))
		}
	}

	for _, rf := range slice.RequiredFiles {
		if rf == "" {
			continue
		}
		full := resolvePath(ws, rf)
		fInfo, statErr := os.Stat(full)
		if statErr != nil || fInfo.IsDir() || fInfo.Size() == 0 {
			res.MissingFiles = append(res.MissingFiles, rf)
		}
	}
	if len(res.MissingFiles) > 0 {
		errParts = append(errParts, fmt.Sprintf("missing_files: %s", strings.Join(res.MissingFiles, ", ")))
	}

	if strings.TrimSpace(slice.VerifyCmd) != "" {
		logPath := filepath.Join(outDir, safeFilename(slice.ID)+".log")
		if verifyErr := runShellCmd(ctx, slice.VerifyCmd, ws, nil, 0, logPath, false); verifyErr != nil {
			res.VerifyOK = false
			errParts = append(errParts, fmt.Sprintf("verify_cmd failed: %v", verifyErr))
		}
	}

	if len(errParts) > 0 {
		res.Status = "FAIL"
		res.Error = strings.Join(errParts, "; ")
	}
	return res, time.Since(start).Nanoseconds()
}

func RunGate(ctx context.Context, spec GateSpec, opts gateOptions) (GateSummary, error) {
	if len(spec.Slices) == 0 {
		return GateSummary{}, fmt.Errorf("gate spec has no slices")
	}
	seenID := make(map[string]struct{}, len(spec.Slices))
	for i, s := range spec.Slices {
		if strings.TrimSpace(s.ID) == "" {
			return GateSummary{}, fmt.Errorf("slice at index %d has empty id", i)
		}
		if _, dup := seenID[s.ID]; dup {
			return GateSummary{}, fmt.Errorf("duplicate slice id %q", s.ID)
		}
		seenID[s.ID] = struct{}{}
	}

	concurrency := opts.Concurrency
	if concurrency <= 0 {
		concurrency = defaultConcurrency()
	}
	if concurrency > len(spec.Slices) {
		concurrency = len(spec.Slices)
	}

	outDir, _, err := prepareOutDir(opts.OutDir)
	if err != nil {
		return GateSummary{}, err
	}

	results := make([]GateSliceResult, len(spec.Slices))
	durNS := make([]int64, len(spec.Slices))
	jobs := make(chan int, len(spec.Slices))
	for i := range spec.Slices {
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
				results[idx], durNS[idx] = verifyGateSlice(ctx, spec.Slices[idx], spec.Repo, spec.BaseRev, outDir)
			}
		}()
	}
	wg.Wait()
	wallDur := time.Since(wallStart)

	fileCount := make(map[string]int)
	var passedCount, failedCount int
	var sumNS int64
	completenessOK := true
	for i, r := range results {
		sumNS += durNS[i]
		if r.Status == "PASS" {
			passedCount++
		} else {
			failedCount++
			completenessOK = false
		}
		if len(r.MissingFiles) > 0 {
			completenessOK = false
		}
		for _, f := range r.ChangedFiles {
			fileCount[f]++
		}
	}

	overlaps := make([]string, 0)
	for f, count := range fileCount {
		if count > 1 {
			overlaps = append(overlaps, f)
		}
	}
	sort.Strings(overlaps)

	return GateSummary{
		Total:          len(spec.Slices),
		Passed:         passedCount,
		Failed:         failedCount,
		CompletenessOK: completenessOK,
		DisjointOK:     len(overlaps) == 0,
		Overlaps:       overlaps,
		WallMS:         wallDur.Milliseconds(),
		Speedup:        computeSpeedup(sumNS, wallDur.Nanoseconds()),
		Slices:         results,
	}, nil
}
