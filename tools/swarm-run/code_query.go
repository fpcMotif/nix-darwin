package main

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

type CodeQueryItem struct {
	ID      string   `json:"id,omitempty"`
	Kind    string   `json:"kind"`
	Target  string   `json:"target,omitempty"`
	Paths   []string `json:"paths,omitempty"`
	Glob    string   `json:"glob,omitempty"`
	MaxHits int      `json:"max_hits,omitempty"`
}

type CodeQuerySpec struct {
	Cwd      string          `json:"cwd,omitempty"`
	MaxBytes int             `json:"max_bytes,omitempty"`
	Queries  []CodeQueryItem `json:"queries"`
}

type CodeQueryResult struct {
	ID         string `json:"id"`
	Kind       string `json:"kind"`
	Engine     string `json:"engine"`
	DurationMS int64  `json:"duration_ms"`
	Output     string `json:"output"`
	Truncated  bool   `json:"truncated,omitempty"`
	Error      string `json:"error,omitempty"`
}

type CodeQueryReport struct {
	Cwd     string            `json:"cwd"`
	Total   int               `json:"total"`
	WallMS  int64             `json:"wall_ms"`
	Results []CodeQueryResult `json:"results"`
}

func cmdCodeQuery(args []string) (bool, error) {
	var specInline, maxBytesStr string
	pos, seen, err := parseArgs(args, map[string]*string{
		"--spec":      &specInline,
		"--max-bytes": &maxBytesStr,
	})
	if err != nil {
		return false, err
	}
	raw, _, err := readSpecBytes(pos, specInline, seen["--spec"], "query", "spec.json")
	if err != nil {
		return false, err
	}
	var spec CodeQuerySpec
	if err := json.Unmarshal(raw, &spec); err != nil {
		return false, fmt.Errorf("parse query spec: %w", err)
	}
	if seen["--max-bytes"] {
		mb, err := parsePositiveInt(maxBytesStr, "--max-bytes")
		if err != nil {
			return false, err
		}
		spec.MaxBytes = mb
	}
	report, err := RunCodeQuery(context.Background(), spec)
	if err != nil {
		return false, err
	}
	if err := emitCompactJSON(report); err != nil {
		return false, err
	}
	for _, r := range report.Results {
		if r.Error != "" {
			return true, nil
		}
	}
	return false, nil
}

func RunCodeQuery(ctx context.Context, spec CodeQuerySpec) (CodeQueryReport, error) {
	if len(spec.Queries) == 0 {
		return CodeQueryReport{}, fmt.Errorf("query requires at least one item in queries")
	}
	if len(spec.Queries) > 20 {
		return CodeQueryReport{}, fmt.Errorf("query accepts at most 20 items (got %d)", len(spec.Queries))
	}
	cwd := spec.Cwd
	if strings.TrimSpace(cwd) == "" {
		cwd = "."
	}
	absCwd, err := filepath.Abs(cwd)
	if err != nil {
		return CodeQueryReport{}, fmt.Errorf("resolve cwd: %w", err)
	}
	info, err := os.Stat(absCwd)
	if err != nil || !info.IsDir() {
		return CodeQueryReport{}, fmt.Errorf("cwd %q is not a directory", absCwd)
	}
	maxBytes := spec.MaxBytes
	if maxBytes <= 0 {
		maxBytes = 8800
	}
	if maxBytes < 512 {
		maxBytes = 512
	}

	env := detectQueryEngines(absCwd)
	results := make([]CodeQueryResult, len(spec.Queries))
	conc := defaultConcurrency()
	if conc > len(spec.Queries) {
		conc = len(spec.Queries)
	}
	jobs := make(chan int, len(spec.Queries))
	for i := range spec.Queries {
		jobs <- i
	}
	close(jobs)

	wallStart := time.Now()
	var wg sync.WaitGroup
	for w := 0; w < conc; w++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for idx := range jobs {
				q := spec.Queries[idx]
				id := strings.TrimSpace(q.ID)
				if id == "" {
					id = fmt.Sprintf("q%d", idx+1)
				}
				start := time.Now()
				engine, out, qErr := executeSingleQuery(ctx, absCwd, env, q)
				res := CodeQueryResult{
					ID:         id,
					Kind:       q.Kind,
					Engine:     engine,
					DurationMS: time.Since(start).Milliseconds(),
					Output:     out,
				}
				if qErr != nil {
					res.Error = qErr.Error()
				}
				results[idx] = res
			}
		}()
	}
	wg.Wait()

	report := CodeQueryReport{
		Cwd:     absCwd,
		Total:   len(spec.Queries),
		WallMS:  time.Since(wallStart).Milliseconds(),
		Results: results,
	}
	fitQueryReportMaxBytes(&report, maxBytes)
	return report, nil
}

type queryEngineEnv struct {
	hasCodeDBSnap bool
	hasTSOrSwift  bool
	hasJJ         bool
	hasGit        bool
	vesaliusBin   string
	codedbBin     string
	bgrepBin      string
	rgBin         string
	fdBin         string
}

func detectQueryEngines(absCwd string) queryEngineEnv {
	var e queryEngineEnv
	e.hasCodeDBSnap = pathExists(filepath.Join(absCwd, "codedb.snapshot"))
	e.hasTSOrSwift = pathExists(filepath.Join(absCwd, "tsconfig.json")) ||
		pathExists(filepath.Join(absCwd, "Package.swift")) ||
		pathExists(filepath.Join(absCwd, "package.json"))
	e.hasJJ = pathExists(filepath.Join(absCwd, ".jj"))
	e.hasGit = pathExists(filepath.Join(absCwd, ".git"))
	e.vesaliusBin, _ = exec.LookPath("vesalius")
	e.codedbBin, _ = exec.LookPath("codedb")
	if e.codedbBin == "" {
		if home, err := os.UserHomeDir(); err == nil {
			cand := filepath.Join(home, "bin", "codedb")
			if pathExists(cand) {
				e.codedbBin = cand
			}
		}
	}
	e.bgrepBin, _ = exec.LookPath("bgrep")
	e.rgBin, _ = exec.LookPath("rg")
	if bfd, err := exec.LookPath("bfd"); err == nil {
		e.fdBin = bfd
	} else {
		e.fdBin, _ = exec.LookPath("fd")
	}
	return e
}

func executeSingleQuery(ctx context.Context, absCwd string, env queryEngineEnv, q CodeQueryItem) (string, string, error) {
	kind := strings.ToLower(strings.TrimSpace(q.Kind))
	target := strings.TrimSpace(q.Target)
	maxHits := q.MaxHits
	if maxHits <= 0 {
		maxHits = 40
	}
	if maxHits > 200 {
		maxHits = 200
	}

	switch kind {
	case "outline":
		paths := q.Paths
		if len(paths) == 0 && target != "" {
			paths = []string{target}
		}
		if len(paths) == 0 {
			return "none", "", fmt.Errorf("outline query requires paths or target")
		}
		if len(paths) > 40 {
			paths = paths[:40]
		}
		return runBatchOutlines(ctx, absCwd, env, paths)

	case "callers":
		if target == "" {
			return "none", "", fmt.Errorf("callers query requires target")
		}
		if env.hasTSOrSwift && env.vesaliusBin != "" {
			if out, ok := runQueryBin(ctx, absCwd, 5*time.Second, env.vesaliusBin, "usages", target, "--repo", absCwd, "--quiet"); ok && out != "" {
				return "vesalius", out, nil
			}
		}
		if env.hasCodeDBSnap && env.codedbBin != "" {
			if out, ok := runQueryBin(ctx, absCwd, 4*time.Second, env.codedbBin, absCwd, "explain", target); ok && out != "" {
				return "codedb", out, nil
			}
		}
		eng, out, err := runTextSearch(ctx, absCwd, env, target, q.Glob, maxHits)
		return eng, out, err

	case "impact":
		if target == "" {
			return "none", "", fmt.Errorf("impact query requires target")
		}
		ext := strings.ToLower(filepath.Ext(target))
		if (env.hasTSOrSwift || ext == ".ts" || ext == ".tsx" || ext == ".swift") && env.vesaliusBin != "" {
			if out, ok := runQueryBin(ctx, absCwd, 5*time.Second, env.vesaliusBin, "impact", target, "--repo", absCwd, "--quiet"); ok && out != "" {
				return "vesalius", out, nil
			}
		}
		stem := strings.TrimSuffix(filepath.Base(target), filepath.Ext(target))
		return runTextSearch(ctx, absCwd, env, stem, q.Glob, maxHits)

	case "symbol":
		if target == "" {
			return "none", "", fmt.Errorf("symbol query requires target")
		}
		if env.hasCodeDBSnap && env.codedbBin != "" {
			if out, ok := runQueryBin(ctx, absCwd, 4*time.Second, env.codedbBin, absCwd, "explain", target); ok && out != "" {
				return "codedb", out, nil
			}
		}
		if env.hasTSOrSwift && env.vesaliusBin != "" {
			if out, ok := runQueryBin(ctx, absCwd, 5*time.Second, env.vesaliusBin, "usages", target, "--repo", absCwd, "--quiet"); ok && out != "" {
				return "vesalius", out, nil
			}
		}
		pat := fmt.Sprintf(`(func|type|struct|class|interface|def|fn|let|const|var)\s+%s\b`, regexp.QuoteMeta(target))
		eng, out, err := runTextSearch(ctx, absCwd, env, pat, q.Glob, maxHits)
		if err == nil && out != "" {
			return eng, out, nil
		}
		return runTextSearch(ctx, absCwd, env, target, q.Glob, maxHits)

	case "feature":
		if target == "" {
			return "none", "", fmt.Errorf("feature query requires target")
		}
		if env.hasTSOrSwift && env.vesaliusBin != "" {
			if out, ok := runQueryBin(ctx, absCwd, 5*time.Second, env.vesaliusBin, "feature-map", target, "--repo", absCwd, "--quiet"); ok && out != "" {
				return "vesalius", out, nil
			}
		}
		if env.hasCodeDBSnap && env.codedbBin != "" {
			if out, ok := runQueryBin(ctx, absCwd, 4*time.Second, env.codedbBin, absCwd, "context", "--local", target); ok && out != "" {
				return "codedb", out, nil
			}
		}
		return runTextSearch(ctx, absCwd, env, target, q.Glob, maxHits)

	case "text":
		if target == "" {
			return "none", "", fmt.Errorf("text query requires target")
		}
		return runTextSearch(ctx, absCwd, env, target, q.Glob, maxHits)

	case "files":
		return runFilesSearch(ctx, absCwd, env, target, q.Glob, maxHits)

	case "vcs":
		return runSafeVCS(ctx, absCwd, env, target)

	default:
		return "none", "", fmt.Errorf("unknown query kind %q (expected outline|symbol|callers|impact|feature|text|files|vcs)", q.Kind)
	}
}

func runBatchOutlines(ctx context.Context, absCwd string, env queryEngineEnv, paths []string) (string, string, error) {
	items := make([]string, len(paths))
	var wg sync.WaitGroup
	for i, p := range paths {
		wg.Add(1)
		go func(idx int, req string) {
			defer wg.Done()
			rf := inspectReconFile(ctx, absCwd, req, env.hasCodeDBSnap, env.vesaliusBin, env.codedbBin)
			if !rf.Exists {
				items[idx] = fmt.Sprintf("=== %s (missing) ===", req)
				return
			}
			outline := rf.Outline
			if outline == "" {
				full := resolvePath(absCwd, req)
				if data, err := os.ReadFile(full); err == nil {
					outline = scanOutline(data, rf.Language)
				}
			}
			if outline == "" {
				items[idx] = fmt.Sprintf("=== %s (%d lines, %s) ===", req, rf.Lines, rf.Language)
			} else {
				items[idx] = fmt.Sprintf("=== %s (%d lines, %s) ===\n%s", req, rf.Lines, rf.Language, outline)
			}
		}(i, p)
	}
	wg.Wait()
	return "outline", strings.Join(items, "\n"), nil
}

func runTextSearch(ctx context.Context, absCwd string, env queryEngineEnv, pattern, glob string, maxHits int) (string, string, error) {
	bin := env.bgrepBin
	eng := "bgrep"
	if bin == "" {
		bin = env.rgBin
		eng = "rg"
	}
	if bin != "" {
		args := []string{"-n", "-m", strconv.Itoa(maxHits)}
		if glob != "" {
			args = append(args, "-g", glob)
		}
		args = append(args, pattern, ".")
		out, _ := runQueryBin(ctx, absCwd, 4*time.Second, bin, args...)
		lines := strings.Split(out, "\n")
		if len(lines) > maxHits {
			out = strings.Join(lines[:maxHits], "\n")
		}
		return eng, out, nil
	}
	out, err := pureGoRegexSearch(absCwd, pattern, glob, maxHits)
	return "go-scan", out, err
}

func pureGoRegexSearch(absCwd, pattern, glob string, maxHits int) (string, error) {
	re, err := regexp.Compile(pattern)
	if err != nil {
		re = regexp.MustCompile(regexp.QuoteMeta(pattern))
	}
	var hits []string
	_ = filepath.WalkDir(absCwd, func(path string, d fs.DirEntry, walkErr error) error {
		if walkErr != nil {
			return nil
		}
		if d.IsDir() {
			if skipWalkDir(d.Name()) && path != absCwd {
				return filepath.SkipDir
			}
			return nil
		}
		if len(hits) >= maxHits {
			return fs.SkipAll
		}
		rel, err := filepath.Rel(absCwd, path)
		if err != nil {
			return nil
		}
		if glob != "" {
			if ok, _ := filepath.Match(glob, filepath.Base(rel)); !ok {
				return nil
			}
		}
		info, err := d.Info()
		if err != nil || info.Size() > 2*1024*1024 {
			return nil
		}
		data, err := os.ReadFile(path)
		if err != nil || bytes.IndexByte(data, 0) >= 0 {
			return nil
		}
		for idx, line := range strings.Split(string(data), "\n") {
			if re.MatchString(line) {
				hits = append(hits, fmt.Sprintf("%s:%d:%s", rel, idx+1, strings.TrimRight(line, "\r")))
				if len(hits) >= maxHits {
					return fs.SkipAll
				}
			}
		}
		return nil
	})
	return strings.Join(hits, "\n"), nil
}

func runFilesSearch(ctx context.Context, absCwd string, env queryEngineEnv, pattern, glob string, maxHits int) (string, string, error) {
	if env.fdBin != "" {
		var args []string
		if glob != "" {
			args = append(args, "-g", glob)
		} else if pattern != "" {
			args = append(args, pattern)
		}
		out, ok := runQueryBin(ctx, absCwd, 3*time.Second, env.fdBin, args...)
		if ok {
			lines := strings.Split(strings.TrimSpace(out), "\n")
			if len(lines) == 1 && lines[0] == "" {
				return "fd", "", nil
			}
			if len(lines) > maxHits {
				lines = lines[:maxHits]
			}
			return "fd", strings.Join(lines, "\n"), nil
		}
	}
	low := strings.ToLower(pattern)
	var matches []string
	_ = filepath.WalkDir(absCwd, func(path string, d fs.DirEntry, walkErr error) error {
		if walkErr != nil {
			return nil
		}
		if d.IsDir() {
			if skipWalkDir(d.Name()) && path != absCwd {
				return filepath.SkipDir
			}
			return nil
		}
		rel, err := filepath.Rel(absCwd, path)
		if err != nil {
			return nil
		}
		if glob != "" {
			if ok, _ := filepath.Match(glob, filepath.Base(rel)); !ok {
				return nil
			}
		}
		if low == "" || strings.Contains(strings.ToLower(rel), low) {
			matches = append(matches, rel)
			if len(matches) >= maxHits {
				return fs.SkipAll
			}
		}
		return nil
	})
	sort.Strings(matches)
	return "go-walk", strings.Join(matches, "\n"), nil
}

func runSafeVCS(ctx context.Context, absCwd string, env queryEngineEnv, sub string) (string, string, error) {
	op := strings.ToLower(strings.TrimSpace(sub))
	if op == "" {
		op = "status"
	}
	if env.hasJJ {
		switch op {
		case "status":
			out, _ := runQueryBin(ctx, absCwd, 3*time.Second, "jj", "--no-pager", "--color=never", "-R", absCwd, "status")
			return "jj", out, nil
		case "log":
			out, _ := runQueryBin(ctx, absCwd, 3*time.Second, "jj", "--no-pager", "--color=never", "-R", absCwd, "log", "-n", "8", "--no-graph", "-T", `change_id.short(8) ++ " " ++ commit_id.short(8) ++ " " ++ description.first_line() ++ "\n"`)
			return "jj", out, nil
		case "diff":
			out, _ := runQueryBin(ctx, absCwd, 3*time.Second, "jj", "--no-pager", "--color=never", "-R", absCwd, "diff", "--stat")
			return "jj", out, nil
		case "workspaces":
			out, _ := runQueryBin(ctx, absCwd, 3*time.Second, "jj", "--no-pager", "--color=never", "-R", absCwd, "workspace", "list")
			return "jj", out, nil
		default:
			return "jj", "", fmt.Errorf("unsupported read-only vcs target %q (expected status|log|diff|workspaces)", sub)
		}
	}
	if env.hasGit {
		switch op {
		case "status":
			out, _ := runQueryBin(ctx, absCwd, 3*time.Second, "git", "-C", absCwd, "status", "--short", "--branch")
			return "git", out, nil
		case "log":
			out, _ := runQueryBin(ctx, absCwd, 3*time.Second, "git", "-C", absCwd, "log", "-n", "8", "--oneline")
			return "git", out, nil
		case "diff":
			out, _ := runQueryBin(ctx, absCwd, 3*time.Second, "git", "-C", absCwd, "diff", "--stat")
			return "git", out, nil
		default:
			return "git", "", fmt.Errorf("unsupported read-only vcs target %q (expected status|log|diff)", sub)
		}
	}
	return "none", "", fmt.Errorf("no .jj or .git repository at %s", absCwd)
}

func skipWalkDir(name string) bool {
	return name == ".git" || name == ".jj" || name == "node_modules" ||
		name == "target" || name == ".direnv" || name == "__pycache__" ||
		strings.HasPrefix(name, "result")
}

func runQueryBin(ctx context.Context, cwd string, timeout time.Duration, bin string, args ...string) (string, bool) {
	runCtx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()
	cmd := exec.CommandContext(runCtx, bin, args...)
	cmd.Dir = cwd
	var stdout bytes.Buffer
	cmd.Stdout = &stdout
	err := cmd.Run()
	out := strings.TrimSpace(ansiEscapeRe.ReplaceAllString(stdout.String(), ""))
	return out, err == nil
}

func fitQueryReportMaxBytes(report *CodeQueryReport, maxBytes int) {
	for {
		b, err := encodeCompactJSON(report)
		if err != nil || len(b) <= maxBytes {
			return
		}
		maxIdx := -1
		maxLen := 0
		for i := range report.Results {
			if len(report.Results[i].Output) > maxLen {
				maxLen = len(report.Results[i].Output)
				maxIdx = i
			}
		}
		if maxIdx < 0 || maxLen == 0 {
			return
		}
		if maxLen <= 80 {
			report.Results[maxIdx].Output = ""
			report.Results[maxIdx].Truncated = true
		} else {
			folded, _ := buildOutputPreview([]byte(report.Results[maxIdx].Output), maxLen/2)
			report.Results[maxIdx].Output = folded
			report.Results[maxIdx].Truncated = true
		}
	}
}
