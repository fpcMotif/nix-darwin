package main

import (
	"context"
	"encoding/json"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"sort"
	"strings"
)

type VerifyCheck struct {
	ID          string   `json:"id"`
	Command     string   `json:"command"`
	Status      string   `json:"status"`
	ExitCode    int      `json:"exit_code"`
	DurationMS  int64    `json:"duration_ms"`
	FirstErrors []string `json:"first_errors,omitempty"`
	Preview     string   `json:"preview,omitempty"`
	LogFile     string   `json:"log_file,omitempty"`
}

type VerifyReport struct {
	Dir            string        `json:"dir"`
	VCS            string        `json:"vcs"`
	ChangedFiles   []string      `json:"changed_files,omitempty"`
	PlannedOnly    bool          `json:"planned_only"`
	Total          int           `json:"total"`
	Passed         int           `json:"passed"`
	Failed         int           `json:"failed"`
	CompletenessOK bool          `json:"completeness_ok"`
	WallMS         int64         `json:"wall_ms"`
	SumTaskMS      int64         `json:"sum_task_ms"`
	Speedup        float64       `json:"speedup"`
	Checks         []VerifyCheck `json:"checks"`
}

type verifyOptions struct {
	Dir         string
	Plan        bool
	WithTests   bool
	Changed     bool
	Only        map[string]bool
	Concurrency int
	TimeoutMS   int
	OutDir      string
}

var errLineRe = regexp.MustCompile(`(?i)(error(\[|:|\b)|fail(ed|ure|:|\b)|✘|panic:|fatal:|[A-Za-z0-9_./-]+\.[A-Za-z0-9]+:[0-9]+(:[0-9]+)?)`)

func cmdVerify(args []string) (bool, error) {
	var onlyStr, concStr, timeoutStr, outDir string
	var planOnly, withTests, changed bool
	pos, seen, err := parseArgsWithBools(
		args,
		map[string]*string{
			"--only":        &onlyStr,
			"--concurrency": &concStr,
			"--timeout-ms":  &timeoutStr,
			"--out-dir":     &outDir,
		},
		map[string]*bool{
			"--plan":       &planOnly,
			"--with-tests": &withTests,
			"--changed":    &changed,
		},
	)
	if err != nil {
		return false, err
	}
	if len(pos) > 1 {
		return false, fmt.Errorf("verify accepts at most one [DIR]")
	}

	opts := verifyOptions{
		Dir:         ".",
		Plan:        planOnly,
		WithTests:   withTests,
		Changed:     changed,
		Concurrency: defaultConcurrency(),
		OutDir:      outDir,
	}
	if len(pos) == 1 && strings.TrimSpace(pos[0]) != "" {
		opts.Dir = pos[0]
	}
	if seen["--only"] {
		opts.Only = make(map[string]bool)
		for _, p := range strings.Split(onlyStr, ",") {
			t := strings.TrimSpace(p)
			if t != "" {
				opts.Only[t] = true
			}
		}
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

	rep, err := RunVerify(context.Background(), opts)
	if err != nil {
		return false, err
	}
	if err := emitCompactJSON(rep); err != nil {
		return false, err
	}
	if rep.PlannedOnly {
		return false, nil
	}
	return !rep.CompletenessOK || rep.Failed != 0, nil
}

func detectChangedFiles(ctx context.Context, absDir, vcs string) []string {
	var raw string
	switch vcs {
	case "jj":
		raw = runQuickCmd(ctx, absDir, "jj", "--no-pager", "--color=never", "-R", absDir, "diff", "--name-only")
		if raw == "" {
			raw = runQuickCmd(ctx, absDir, "jj", "--no-pager", "--color=never", "-R", absDir, "diff", "-r", "@-", "--name-only")
		}
	case "git":
		raw = runQuickCmd(ctx, absDir, "git", "-C", absDir, "diff", "--name-only", "HEAD")
		untracked := runQuickCmd(ctx, absDir, "git", "-C", absDir, "ls-files", "--others", "--exclude-standard")
		if untracked != "" {
			if raw != "" {
				raw += "\n" + untracked
			} else {
				raw = untracked
			}
		}
	}
	if raw == "" {
		return nil
	}
	seen := make(map[string]bool)
	var out []string
	for _, line := range strings.Split(raw, "\n") {
		f := strings.TrimSpace(line)
		if f != "" && !seen[f] {
			seen[f] = true
			out = append(out, f)
		}
	}
	sort.Strings(out)
	return out
}

func jsRunnerForDir(absDir string) string {
	if pathExists(filepath.Join(absDir, "pnpm-lock.yaml")) {
		if _, err := exec.LookPath("pnpm"); err == nil {
			return "pnpm run"
		}
	}
	return "bun run"
}

func nixSystemName() string {
	arch := runtime.GOARCH
	switch arch {
	case "amd64":
		arch = "x86_64"
	case "arm64":
		arch = "aarch64"
	}
	osName := runtime.GOOS
	return fmt.Sprintf("%s-%s", arch, osName)
}

func discoverNixChecks(absDir string, changed []string, withTests bool) []CmdItem {
	if !pathExists(filepath.Join(absDir, "flake.nix")) {
		return nil
	}
	if !pathExists(filepath.Join(absDir, "tests", "default.nix")) {
		return nil
	}
	sys := nixSystemName()
	wanted := make(map[string]bool)
	for _, f := range changed {
		switch {
		case strings.HasPrefix(f, "pkgs/claude-hooks/hooks.c"), strings.HasPrefix(f, "modules/home/claude/hooks/"):
			wanted["unit-shell-guard"] = true
			wanted["unit-search-guard"] = true
			wanted["unit-agy-guard"] = true
			wanted["unit-shell-routing"] = true
		case strings.HasPrefix(f, "modules/home/antigravity/"):
			wanted["unit-agy-guard"] = true
			wanted["unit-agent-guides"] = true
		case strings.HasPrefix(f, "pkgs/claude-hooks/atuin-port-hook.c"), strings.Contains(f, "atuin-port-hook"):
			wanted["unit-atuin-port-hook"] = true
		case strings.HasPrefix(f, "pkgs/claude-hooks/doc-lock.c"), strings.HasPrefix(f, "modules/home/doc-lock/"):
			wanted["unit-doc-lock"] = true
		case strings.HasPrefix(f, "pkgs/claude-hooks/agent-checkout.c"), strings.HasPrefix(f, "modules/home/workspace-backend/"):
			wanted["unit-agent-checkout"] = true
		case strings.HasPrefix(f, "modules/home/agent-instructions/"), strings.HasPrefix(f, "modules/home/claude/adapter.md"), strings.HasPrefix(f, "modules/home/claude/router.md"), strings.HasPrefix(f, "modules/home/claude/tool.md"):
			wanted["unit-agent-guides"] = true
		case strings.HasPrefix(f, "tools/swarm-run/"):
			wanted["unit-swarm-run"] = true
		case strings.HasPrefix(f, "modules/home/skills/"), strings.HasPrefix(f, "modules/home/skill-placement.nix"), strings.HasPrefix(f, "modules/home/claude/skill-curation.nix"):
			wanted["unit-skill-drift"] = true
		}
	}
	if len(wanted) == 0 && withTests {
		wanted["smoke"] = true
	}
	var names []string
	for k := range wanted {
		names = append(names, k)
	}
	sort.Strings(names)
	items := make([]CmdItem, 0, len(names))
	for _, name := range names {
		items = append(items, CmdItem{
			ID:      "nix-" + name,
			Command: fmt.Sprintf("nix build --no-link %s#checks.%s.%s", shellQuote(absDir), sys, name),
		})
	}
	return items
}

func discoverChecks(absDir string, changed []string, opts verifyOptions) []CmdItem {
	var items []CmdItem
	add := func(id, cmd string) {
		if len(opts.Only) > 0 && !opts.Only[id] {
			return
		}
		items = append(items, CmdItem{ID: id, Command: fmt.Sprintf("cd %s && %s", shellQuote(absDir), cmd)})
	}

	if pathExists(filepath.Join(absDir, "hk.pkl")) {
		if _, err := exec.LookPath("hk"); err == nil {
			if opts.Changed {
				add("hk", "hk check")
			} else {
				add("hk", "hk check --all")
			}
		}
	}

	pkgPath := filepath.Join(absDir, "package.json")
	if data, err := os.ReadFile(pkgPath); err == nil {
		var pkg struct {
			Scripts map[string]string `json:"scripts"`
		}
		if json.Unmarshal(data, &pkg) == nil && len(pkg.Scripts) > 0 {
			runner := jsRunnerForDir(absDir)
			for _, tc := range []string{"check-types", "typecheck", "type-check", "types"} {
				if _, ok := pkg.Scripts[tc]; ok {
					add("typecheck", runner+" "+tc)
					break
				}
			}
			if _, hasCheck := pkg.Scripts["check"]; hasCheck {
				hasExplicitTC := false
				for _, tc := range []string{"check-types", "typecheck", "type-check", "types"} {
					if _, ok := pkg.Scripts[tc]; ok {
						hasExplicitTC = true
					}
				}
				if !hasExplicitTC {
					add("check", runner+" check")
				}
			}
			if _, ok := pkg.Scripts["lint"]; ok {
				add("lint", runner+" lint")
			}
			for _, extra := range []string{"lint:boundaries", "lint:types", "lint:unused", "lint:test-mocks"} {
				if _, ok := pkg.Scripts[extra]; ok {
					add(strings.ReplaceAll(extra, ":", "-"), runner+" "+extra)
				}
			}
			for _, fc := range []string{"format:check", "fmt:check"} {
				if _, ok := pkg.Scripts[fc]; ok {
					add("format-check", runner+" "+fc)
					break
				}
			}
			if opts.WithTests {
				if _, ok := pkg.Scripts["test:unit"]; ok {
					add("test", runner+" test:unit")
				} else if _, ok := pkg.Scripts["test"]; ok {
					add("test", runner+" test")
				}
			}
		}
	}

	pyprojPath := filepath.Join(absDir, "pyproject.toml")
	if pyData, err := os.ReadFile(pyprojPath); err == nil {
		pyText := string(pyData)
		if _, err := exec.LookPath("ruff"); err == nil && (strings.Contains(pyText, "[tool.ruff") || pathExists(filepath.Join(absDir, "ruff.toml"))) {
			add("ruff-check", "ruff check .")
			add("ruff-format", "ruff format --check .")
		}
		if strings.Contains(pyText, "[tool.ty") {
			add("ty", "uvx ty check")
		} else if strings.Contains(pyText, "[tool.pyright") {
			add("pyright", "uv run pyright")
		} else if strings.Contains(pyText, "[tool.mypy") {
			add("mypy", "uv run mypy .")
		}
		if opts.WithTests && (strings.Contains(pyText, "[tool.pytest") || pathExists(filepath.Join(absDir, "tests"))) {
			add("pytest", "uv run pytest")
		}
	}

	if pathExists(filepath.Join(absDir, "go.mod")) {
		add("go-vet", "go vet ./...")
		if opts.WithTests {
			add("go-test", "go test ./...")
		}
	}

	if pathExists(filepath.Join(absDir, "Cargo.toml")) {
		cargoBin := "cargo"
		if _, err := exec.LookPath("mbx"); err == nil {
			cargoBin = "mbx"
		}
		add("rust-check", cargoBin+" check")
		if opts.WithTests {
			add("rust-test", cargoBin+" test")
		}
	}

	if pathExists(filepath.Join(absDir, "build.zig")) {
		prefix := ""
		if pathExists(filepath.Join(absDir, "mise.toml")) {
			if _, err := exec.LookPath("mise"); err == nil {
				prefix = "mise exec -- "
			}
		}
		if opts.WithTests {
			add("zig-test", prefix+"zig build test")
		} else {
			add("zig-build", prefix+"zig build")
		}
	}

	for _, nixItem := range discoverNixChecks(absDir, changed, opts.WithTests) {
		if len(opts.Only) > 0 && !opts.Only[nixItem.ID] {
			continue
		}
		items = append(items, nixItem)
	}

	return items
}

func extractFirstErrors(logFile, fallback string, maxLines int) []string {
	var text string
	if logFile != "" {
		if raw, err := os.ReadFile(logFile); err == nil {
			text = string(raw)
		}
	}
	if text == "" {
		text = fallback
	}
	if text == "" {
		return nil
	}
	var hits []string
	for _, rawLine := range strings.Split(text, "\n") {
		line := strings.TrimSpace(strings.TrimRight(rawLine, "\r"))
		if line == "" {
			continue
		}
		if errLineRe.MatchString(line) {
			if len(line) > 220 {
				line = line[:220] + "..."
			}
			hits = append(hits, line)
			if len(hits) >= maxLines {
				break
			}
		}
	}
	return hits
}

func RunVerify(ctx context.Context, opts verifyOptions) (VerifyReport, error) {
	absDir, err := filepath.Abs(opts.Dir)
	if err != nil {
		return VerifyReport{}, err
	}
	st, err := os.Stat(absDir)
	if err != nil || !st.IsDir() {
		return VerifyReport{}, fmt.Errorf("%s is not a directory", absDir)
	}

	vcs := "none"
	if pathExists(filepath.Join(absDir, ".jj")) {
		vcs = "jj"
	} else if pathExists(filepath.Join(absDir, ".git")) {
		vcs = "git"
	}

	var changed []string
	if opts.Changed || pathExists(filepath.Join(absDir, "flake.nix")) {
		changed = detectChangedFiles(ctx, absDir, vcs)
	}

	items := discoverChecks(absDir, changed, opts)
	if opts.Plan || len(items) == 0 {
		checks := make([]VerifyCheck, len(items))
		for i, it := range items {
			checks[i] = VerifyCheck{
				ID:      it.ID,
				Command: it.Command,
				Status:  "planned",
			}
		}
		return VerifyReport{
			Dir:            absDir,
			VCS:            vcs,
			ChangedFiles:   changed,
			PlannedOnly:    opts.Plan,
			Total:          len(checks),
			CompletenessOK: true,
			Speedup:        1.0,
			Checks:         checks,
		}, nil
	}

	sum, err := RunCmdParallel(ctx, items, cmdParallelOptions{
		Concurrency:    opts.Concurrency,
		TimeoutMS:      opts.TimeoutMS,
		MaxOutputBytes: 1536,
		OutDir:         opts.OutDir,
		Named:          true,
	})
	if err != nil {
		return VerifyReport{}, err
	}

	cmdByID := make(map[string]string, len(items))
	for _, it := range items {
		cmdByID[it.ID] = it.Command
	}

	checks := make([]VerifyCheck, len(sum.Results))
	for i, res := range sum.Results {
		vc := VerifyCheck{
			ID:         res.ID,
			Command:    cmdByID[res.ID],
			Status:     res.Status,
			ExitCode:   res.ExitCode,
			DurationMS: res.DurationMS,
			LogFile:    res.LogFile,
		}
		if res.Status != "ok" {
			vc.FirstErrors = extractFirstErrors(res.LogFile, res.Preview, 15)
			vc.Preview = res.Preview
		}
		checks[i] = vc
	}

	return VerifyReport{
		Dir:            absDir,
		VCS:            vcs,
		ChangedFiles:   changed,
		PlannedOnly:    false,
		Total:          sum.Total,
		Passed:         sum.Passed,
		Failed:         sum.Failed,
		CompletenessOK: sum.CompletenessOK,
		WallMS:         sum.WallMS,
		SumTaskMS:      sum.SumTaskMS,
		Speedup:        sum.Speedup,
		Checks:         checks,
	}, nil
}
