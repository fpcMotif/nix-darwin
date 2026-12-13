package main

import (
	"bytes"
	"context"
	"fmt"
	"go/ast"
	"go/parser"
	"go/token"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"sync"
	"time"
	"unicode/utf8"
)

type ReconFile struct {
	Path     string `json:"path"`
	Exists   bool   `json:"exists"`
	Lines    int    `json:"lines"`
	Bytes    int64  `json:"bytes"`
	Language string `json:"language"`
	Outline  string `json:"outline"`
}

type ReconReport struct {
	Dir        string      `json:"dir"`
	VCS        string      `json:"vcs"`
	Markers    []string    `json:"markers"`
	Status     string      `json:"status"`
	Log        string      `json:"log"`
	Workspaces string      `json:"workspaces"`
	Files      []ReconFile `json:"files"`
}

var reconMarkerNames = []string{
	"flake.nix",
	"justfile",
	"hk.pkl",
	"package.json",
	"Cargo.toml",
	"go.mod",
	"pyproject.toml",
	"AGENTS.md",
	"CLAUDE.md",
	"GLOSSARY.md",
	"codedb.snapshot",
	".jj",
	".git",
}

var nixAttrOutlineRe = regexp.MustCompile(`^  [a-zA-Z0-9_.-]+ =`)

func cmdRecon(args []string) (bool, error) {
	var filesRaw, maxBytesStr string
	pos, seen, err := parseArgs(args, map[string]*string{
		"--files":     &filesRaw,
		"--max-bytes": &maxBytesStr,
	})
	if err != nil {
		return false, err
	}
	if len(pos) > 1 {
		return false, fmt.Errorf("recon accepts at most one DIR argument")
	}
	dir := "."
	if len(pos) == 1 {
		dir = pos[0]
	}
	maxBytes := 16384
	if seen["--max-bytes"] {
		maxBytes, err = parsePositiveInt(maxBytesStr, "--max-bytes")
		if err != nil {
			return false, err
		}
	}

	var filePaths []string
	if seen["--files"] {
		for _, part := range strings.Split(filesRaw, ",") {
			trimmed := strings.TrimSpace(part)
			if trimmed != "" {
				filePaths = append(filePaths, trimmed)
			}
		}
	}

	report, err := RunRecon(context.Background(), dir, filePaths)
	if err != nil {
		return false, err
	}
	payload, err := fitReconMaxBytes(&report, maxBytes)
	if err != nil {
		return false, err
	}
	_, err = os.Stdout.Write(payload)
	return false, err
}

func RunRecon(ctx context.Context, dir string, filePaths []string) (ReconReport, error) {
	absDir, err := filepath.Abs(dir)
	if err != nil {
		return ReconReport{}, err
	}
	info, err := os.Stat(absDir)
	if err != nil {
		return ReconReport{}, err
	}
	if !info.IsDir() {
		return ReconReport{}, fmt.Errorf("%s is not a directory", absDir)
	}

	hasJJ := pathExists(filepath.Join(absDir, ".jj"))
	hasGit := pathExists(filepath.Join(absDir, ".git"))
	vcs := "none"
	if hasJJ {
		vcs = "jj"
	} else if hasGit {
		vcs = "git"
	}

	hasCodeDBSnapshot := pathExists(filepath.Join(absDir, "codedb.snapshot"))
	vesaliusBin, _ := exec.LookPath("vesalius")
	codedbBin, _ := exec.LookPath("codedb")

	markers := make([]string, 0, len(reconMarkerNames))
	files := make([]ReconFile, len(filePaths))
	var statusOut, logOut, wsOut string

	var wg sync.WaitGroup

	wg.Add(1)
	go func() {
		defer wg.Done()
		for _, m := range reconMarkerNames {
			if pathExists(filepath.Join(absDir, m)) {
				markers = append(markers, m)
			}
		}
	}()

	switch vcs {
	case "jj":
		wg.Add(3)
		go func() {
			defer wg.Done()
			statusOut = runQuickCmd(ctx, absDir, "jj", "--no-pager", "--color=never", "-R", absDir, "status")
		}()
		go func() {
			defer wg.Done()
			logOut = runQuickCmd(ctx, absDir, "jj", "--no-pager", "--color=never", "-R", absDir, "log", "--no-graph", "-r", "present(@) | present(@-)", "-T", `commit_id.short(12) ++ " " ++ description.first_line() ++ "\n"`)
		}()
		go func() {
			defer wg.Done()
			wsOut = runQuickCmd(ctx, absDir, "jj", "--no-pager", "--color=never", "-R", absDir, "workspace", "list")
		}()
	case "git":
		wg.Add(2)
		go func() {
			defer wg.Done()
			statusOut = runQuickCmd(ctx, absDir, "git", "-C", absDir, "status", "--short", "--branch")
		}()
		go func() {
			defer wg.Done()
			logOut = runQuickCmd(ctx, absDir, "git", "-C", absDir, "log", "-n", "2", "--oneline")
		}()
	}

	for i, reqPath := range filePaths {
		wg.Add(1)
		go func(idx int, p string) {
			defer wg.Done()
			files[idx] = inspectReconFile(ctx, absDir, p, hasCodeDBSnapshot, vesaliusBin, codedbBin)
		}(i, reqPath)
	}

	wg.Wait()

	return ReconReport{
		Dir:        absDir,
		VCS:        vcs,
		Markers:    markers,
		Status:     statusOut,
		Log:        logOut,
		Workspaces: wsOut,
		Files:      files,
	}, nil
}

func pathExists(p string) bool {
	_, err := os.Stat(p)
	return err == nil
}

func runQuickCmd(ctx context.Context, cwd, bin string, args ...string) string {
	runCtx, cancel := context.WithTimeout(ctx, 2*time.Second)
	defer cancel()
	cmd := exec.CommandContext(runCtx, bin, args...)
	cmd.Dir = cwd
	var stdout bytes.Buffer
	cmd.Stdout = &stdout
	if err := cmd.Run(); err != nil {
		return ""
	}
	return strings.TrimSpace(stdout.String())
}

func detectLanguage(p string) string {
	base := strings.ToLower(filepath.Base(p))
	switch base {
	case "justfile":
		return "just"
	case "dockerfile":
		return "dockerfile"
	case "makefile":
		return "make"
	}
	switch strings.ToLower(filepath.Ext(p)) {
	case ".go":
		return "go"
	case ".nix":
		return "nix"
	case ".ts", ".mts", ".cts":
		return "typescript"
	case ".tsx":
		return "tsx"
	case ".js", ".mjs", ".cjs":
		return "javascript"
	case ".jsx":
		return "jsx"
	case ".swift":
		return "swift"
	case ".rs":
		return "rust"
	case ".py":
		return "python"
	case ".c", ".h":
		return "c"
	case ".cpp", ".cc", ".cxx", ".hpp":
		return "cpp"
	case ".zig":
		return "zig"
	case ".md", ".mdx":
		return "markdown"
	case ".json":
		return "json"
	case ".toml":
		return "toml"
	case ".yaml", ".yml":
		return "yaml"
	case ".pkl":
		return "pkl"
	case ".sh", ".bash", ".zsh":
		return "shell"
	default:
		ext := strings.TrimPrefix(strings.ToLower(filepath.Ext(p)), ".")
		if ext != "" {
			return ext
		}
		return "unknown"
	}
}

func countLines(data []byte) int {
	if len(data) == 0 {
		return 0
	}
	n := bytes.Count(data, []byte{'\n'})
	if data[len(data)-1] != '\n' {
		n++
	}
	return n
}

func inspectReconFile(ctx context.Context, absDir, reqPath string, hasCodeDBSnapshot bool, vesaliusBin, codedbBin string) ReconFile {
	fullPath := resolvePath(absDir, reqPath)
	lang := detectLanguage(fullPath)
	info, err := os.Stat(fullPath)
	if err != nil || info.IsDir() {
		return ReconFile{
			Path:     reqPath,
			Exists:   false,
			Lines:    0,
			Bytes:    0,
			Language: lang,
			Outline:  "",
		}
	}
	data, err := os.ReadFile(fullPath)
	if err != nil {
		return ReconFile{
			Path:     reqPath,
			Exists:   false,
			Lines:    0,
			Bytes:    0,
			Language: lang,
			Outline:  "",
		}
	}
	lines := countLines(data)
	outline := ""
	if lines > 80 {
		target := fullPath
		if rel, relErr := filepath.Rel(absDir, fullPath); relErr == nil && !strings.HasPrefix(rel, "..") {
			target = rel
		}
		ext := strings.ToLower(filepath.Ext(fullPath))
		if (ext == ".ts" || ext == ".tsx" || ext == ".swift") && vesaliusBin != "" {
			outline = runQuickCmd(ctx, absDir, vesaliusBin, "outline", target, "--repo", absDir, "--quiet")
		}
		if outline == "" && hasCodeDBSnapshot && codedbBin != "" {
			outline = runQuickCmd(ctx, absDir, codedbBin, absDir, "outline", target)
		}
		if outline == "" {
			outline = scanOutline(data, lang)
		}
	}
	return ReconFile{
		Path:     reqPath,
		Exists:   true,
		Lines:    lines,
		Bytes:    info.Size(),
		Language: lang,
		Outline:  outline,
	}
}

func isOutlineMatch(line, trimmed, lang string) bool {
	if strings.HasPrefix(trimmed, "func ") ||
		strings.HasPrefix(trimmed, "type ") ||
		strings.HasPrefix(trimmed, "static ") ||
		strings.HasPrefix(trimmed, "class ") ||
		strings.HasPrefix(trimmed, "interface ") ||
		strings.HasPrefix(trimmed, "export ") ||
		strings.HasPrefix(trimmed, "## ") ||
		strings.HasPrefix(trimmed, "fn ") ||
		strings.HasPrefix(trimmed, "pub fn ") ||
		strings.HasPrefix(trimmed, "struct ") ||
		strings.HasPrefix(trimmed, "enum ") ||
		strings.HasPrefix(trimmed, "def ") {
		return true
	}
	if lang == "markdown" && (strings.HasPrefix(trimmed, "# ") || strings.HasPrefix(trimmed, "### ")) {
		return true
	}
	return nixAttrOutlineRe.MatchString(line)
}

func scanGoASTOutline(data []byte) string {
	fset := token.NewFileSet()
	file, err := parser.ParseFile(fset, "", data, 0)
	if err != nil || file == nil {
		return ""
	}
	rawLines := strings.Split(string(data), "\n")
	headerAt := func(lineNo int) string {
		if lineNo >= 1 && lineNo <= len(rawLines) {
			return strings.TrimSpace(strings.TrimRight(rawLines[lineNo-1], "\r"))
		}
		return ""
	}
	var out []string
	for _, decl := range file.Decls {
		switch d := decl.(type) {
		case *ast.FuncDecl:
			start := fset.Position(d.Pos()).Line
			end := fset.Position(d.End()).Line
			hdr := headerAt(start)
			if hdr == "" {
				hdr = "func " + d.Name.Name
			}
			out = append(out, fmt.Sprintf("L%d: %s [L%d-%d]", start, hdr, start, end))
		case *ast.GenDecl:
			if d.Tok == token.IMPORT {
				continue
			}
			for _, spec := range d.Specs {
				switch s := spec.(type) {
				case *ast.TypeSpec:
					start := fset.Position(s.Pos()).Line
					end := fset.Position(s.End()).Line
					hdr := headerAt(start)
					if hdr == "" {
						hdr = "type " + s.Name.Name
					}
					out = append(out, fmt.Sprintf("L%d: %s [L%d-%d]", start, hdr, start, end))
				case *ast.ValueSpec:
					if len(s.Names) > 0 {
						start := fset.Position(s.Pos()).Line
						hdr := headerAt(start)
						if hdr == "" {
							hdr = strings.ToLower(d.Tok.String()) + " " + s.Names[0].Name
						}
						out = append(out, fmt.Sprintf("L%d: %s", start, hdr))
					}
				}
			}
		}
	}
	return strings.Join(out, "\n")
}

func scanOutline(data []byte, lang string) string {
	if lang == "go" {
		if astOut := scanGoASTOutline(data); astOut != "" {
			return astOut
		}
	}
	rawLines := strings.Split(string(data), "\n")
	var out []string
	for i, raw := range rawLines {
		line := strings.TrimRight(raw, "\r")
		trimmed := strings.TrimSpace(line)
		if trimmed == "" {
			continue
		}
		if isOutlineMatch(line, trimmed, lang) {
			out = append(out, fmt.Sprintf("L%d: %s", i+1, trimmed))
		}
	}
	return strings.Join(out, "\n")
}

func truncateText(s string, maxLen int) string {
	if len(s) <= maxLen {
		return s
	}
	const marker = "\n...[truncated]"
	if maxLen <= len(marker) {
		return ""
	}
	keep := maxLen - len(marker)
	for keep > 0 && !utf8.RuneStart(s[keep]) {
		keep--
	}
	if keep == 0 {
		return ""
	}
	return s[:keep] + marker
}

func fitReconMaxBytes(report *ReconReport, maxBytes int) ([]byte, error) {
	b, err := encodeCompactJSON(report)
	if err != nil {
		return nil, err
	}
	for len(b) > maxBytes {
		maxIdx := -1
		maxLen := 0
		for i := range report.Files {
			if len(report.Files[i].Outline) > maxLen {
				maxLen = len(report.Files[i].Outline)
				maxIdx = i
			}
		}
		if maxIdx < 0 {
			break
		}
		if maxLen <= 64 {
			report.Files[maxIdx].Outline = ""
		} else {
			report.Files[maxIdx].Outline = truncateText(report.Files[maxIdx].Outline, maxLen/2)
		}
		b, err = encodeCompactJSON(report)
		if err != nil {
			return nil, err
		}
	}
	for len(b) > maxBytes {
		fields := []*string{&report.Status, &report.Log, &report.Workspaces}
		var longest *string
		maxLen := 0
		for _, f := range fields {
			if len(*f) > maxLen {
				maxLen = len(*f)
				longest = f
			}
		}
		if longest == nil {
			break
		}
		if maxLen <= 32 {
			*longest = ""
		} else {
			*longest = truncateText(*longest, maxLen/2)
		}
		b, err = encodeCompactJSON(report)
		if err != nil {
			return nil, err
		}
	}
	for len(b) > maxBytes && len(report.Files) > 0 {
		report.Files = report.Files[:len(report.Files)-1]
		b, err = encodeCompactJSON(report)
		if err != nil {
			return nil, err
		}
	}
	for len(b) > maxBytes && len(report.Markers) > 0 {
		report.Markers = report.Markers[:len(report.Markers)-1]
		b, err = encodeCompactJSON(report)
		if err != nil {
			return nil, err
		}
	}
	return b, nil
}
