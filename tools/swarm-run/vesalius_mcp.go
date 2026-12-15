package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"
)

const vesaliusCallTimeout = 60 * time.Second

type vesaliusServer struct {
	bin     string
	home    string
	timeout time.Duration
	mu      sync.Mutex
	repos   map[string]*vesaliusRepo
}

type vesaliusRepo struct {
	refreshing  chan struct{}
	refreshedAt time.Time
}

type vesaliusArgs struct {
	Repo         string `json:"repo"`
	Target       string `json:"target"`
	File         string `json:"file"`
	Change       string `json:"change"`
	Page         int    `json:"page"`
	Question     string `json:"question"`
	Focus        string `json:"focus"`
	Path         string `json:"path"`
	IncludeTests bool   `json:"include_tests"`
}

func cmdVesaliusMCP(args []string) (bool, error) {
	bin := "vesalius"
	pos, _, err := parseArgs(args, map[string]*string{"--bin": &bin})
	if err != nil {
		return false, err
	}
	if len(pos) > 0 {
		return false, fmt.Errorf("vesalius-mcp takes no positional arguments")
	}
	home, _ := os.UserHomeDir()
	v := &vesaliusServer{bin: bin, home: home, timeout: vesaliusCallTimeout}
	r := stdinOverride
	if r == nil {
		r = os.Stdin
	}
	return false, v.server().serve(context.Background(), r, os.Stdout)
}

func (v *vesaliusServer) server() *mcpServer {
	return &mcpServer{
		name:       "vesalius",
		catalog:    vesaliusToolCatalog,
		dispatch:   v.call,
		concurrent: true,
	}
}

func (v *vesaliusServer) call(ctx context.Context, p mcpCallParams) mcpToolResult {
	var a vesaliusArgs
	if len(p.Arguments) > 0 {
		if err := json.Unmarshal(p.Arguments, &a); err != nil {
			return mcpErrResult(fmt.Errorf("parse %s arguments: %w", p.Name, err))
		}
	}
	if a.Target == "" {
		a.Target = a.File
	}
	argv, err := vesaliusArgv(p.Name, a)
	if err != nil {
		return mcpErrResult(err)
	}
	repo, err := v.resolveRepo(a)
	if err != nil {
		return mcpErrResult(err)
	}
	argv = append(argv, "--repo="+repo, "--quiet")
	arrived := time.Now()
	runCtx, cancel := context.WithTimeout(ctx, v.timeout)
	defer cancel()

	state := v.repo(repo)
	select {
	case state.refreshing <- struct{}{}:
	case <-runCtx.Done():
		return v.timeoutResult(p.Name, repo)
	}
	if state.refreshedAt.After(arrived) {
		<-state.refreshing
		return v.run(runCtx, p.Name, repo, append(argv, "--no-refresh"))
	}
	defer func() { <-state.refreshing }()
	started := time.Now()
	res := v.run(runCtx, p.Name, repo, argv)
	if !res.IsError {
		state.refreshedAt = started
	}
	return res
}

func (v *vesaliusServer) repo(root string) *vesaliusRepo {
	v.mu.Lock()
	defer v.mu.Unlock()
	if v.repos == nil {
		v.repos = make(map[string]*vesaliusRepo)
	}
	state := v.repos[root]
	if state == nil {
		state = &vesaliusRepo{refreshing: make(chan struct{}, 1)}
		v.repos[root] = state
	}
	return state
}

func (v *vesaliusServer) timeoutResult(tool, repo string) mcpToolResult {
	return mcpErrResult(fmt.Errorf("vesalius %s gave no answer for %s within %s; use code_query or bgrep", tool, repo, v.timeout))
}

func (v *vesaliusServer) run(runCtx context.Context, tool, repo string, argv []string) mcpToolResult {
	cmd := exec.CommandContext(runCtx, v.bin, argv...)
	cmd.Dir = repo
	cmd.WaitDelay = 200 * time.Millisecond
	var stdout, stderr bytes.Buffer
	cmd.Stdout = &stdout
	cmd.Stderr = &stderr
	err := cmd.Run()
	out := strings.TrimSpace(ansiEscapeRe.ReplaceAllString(stdout.String(), ""))
	if err == nil {
		return mcpToolResult{Content: []mcpTextContent{{Type: "text", Text: out}}}
	}
	if errors.Is(runCtx.Err(), context.DeadlineExceeded) {
		return v.timeoutResult(tool, repo)
	}
	detail := strings.TrimSpace(out + "\n" + strings.TrimSpace(ansiEscapeRe.ReplaceAllString(stderr.String(), "")))
	if detail == "" {
		detail = err.Error()
	}
	return mcpErrResult(errors.New(detail))
}

func vesaliusArgv(tool string, a vesaliusArgs) ([]string, error) {
	positional := func(sub, value, field string) ([]string, error) {
		if strings.TrimSpace(value) == "" {
			return nil, fmt.Errorf("%s requires %s", tool, field)
		}
		if strings.HasPrefix(value, "-") {
			return nil, fmt.Errorf("%s %s must not start with a dash", tool, field)
		}
		return []string{sub, value}, nil
	}
	optional := func(argv []string, flag, value string) []string {
		if value == "" {
			return argv
		}
		return append(argv, flag+"="+value)
	}
	switch tool {
	case "usages":
		argv, err := positional("usages", a.Target, "target")
		if err != nil {
			return nil, err
		}
		argv = optional(argv, "--change", a.Change)
		if a.Page > 0 {
			argv = append(argv, "--page="+strconv.Itoa(a.Page))
		}
		return argv, nil
	case "outline":
		return positional("outline", a.Target, "target")
	case "feature_map":
		argv, err := positional("feature-map", a.Question, "question")
		if err != nil {
			return nil, err
		}
		return optional(argv, "--focus", a.Focus), nil
	case "architecture":
		return optional([]string{"architecture", "--v2"}, "--focus", a.Focus), nil
	case "dependency_cycles":
		argv := optional([]string{"dependency-cycles"}, "--path", a.Path)
		if a.IncludeTests {
			argv = append(argv, "--include-tests")
		}
		return argv, nil
	default:
		return nil, fmt.Errorf("unknown tool %q", tool)
	}
}

func (v *vesaliusServer) resolveRepo(a vesaliusArgs) (string, error) {
	start := strings.TrimSpace(a.Repo)
	explicit := start != ""
	if !explicit {
		for _, candidate := range []string{a.Target, a.Focus, a.Path} {
			if filepath.IsAbs(candidate) {
				start = candidate
				break
			}
		}
	}
	if !filepath.IsAbs(start) {
		return "", fmt.Errorf("pass repo as the absolute checkout root, for example repo=%s", filepath.Join(v.home, "devv", "PROJECT"))
	}
	start = filepath.Clean(start)
	if explicit {
		if info, err := os.Stat(start); err != nil || !info.IsDir() {
			return "", fmt.Errorf("repo %q is not a directory", start)
		}
	}
	for dir := start; !v.tooBroad(dir); dir = filepath.Dir(dir) {
		if pathExists(filepath.Join(dir, ".git")) || pathExists(filepath.Join(dir, ".jj")) {
			return dir, nil
		}
	}
	if explicit && !v.tooBroad(start) {
		return start, nil
	}
	return "", fmt.Errorf("%q is not inside a repository; pass repo as the absolute checkout root", start)
}

func (v *vesaliusServer) tooBroad(dir string) bool {
	if dir == string(filepath.Separator) {
		return true
	}
	return v.home != "" && (dir == v.home || strings.HasPrefix(v.home, dir+string(filepath.Separator)))
}

func vesaliusToolCatalog() []mcpToolDef {
	str := func(description string) map[string]any {
		return map[string]any{"type": "string", "description": description}
	}
	tool := func(name, description string, required []string, properties map[string]any) mcpToolDef {
		properties["repo"] = str("Absolute path of the checkout root. This server is shared by every workspace, so always pass it.")
		return mcpToolDef{
			Name:        name,
			Description: description,
			InputSchema: map[string]any{
				"type":       "object",
				"properties": properties,
				"required":   append([]string{"repo"}, required...),
			},
		}
	}
	return []mcpToolDef{
		tool("usages",
			"Who calls, uses, imports or depends on a TS/Swift symbol or file: every site as file:line plus code, with a completeness check. With change, the edit list and tests to run.",
			[]string{"target"},
			map[string]any{
				"target": str("Type.member, Type.method(label:), file path, path#Name, path:line, folder, or module."),
				"change": map[string]any{"type": "string", "enum": []string{"rename", "signature", "remove"}},
				"page":   map[string]any{"type": "integer", "minimum": 1},
			}),
		tool("outline",
			"Compact outline of a TS/Swift file, type, folder or function: signatures, line ranges and calls, at about a fifth of the tokens of reading it.",
			[]string{"target"},
			map[string]any{"target": str("File, folder, type or function.")}),
		tool("feature_map",
			"Where and how a feature or behaviour is implemented: core types and functions with their decisive lines and call sites.",
			[]string{"question"},
			map[string]any{
				"question": str("The user's question, verbatim."),
				"focus":    str("Optional file, folder or symbol to anchor on."),
			}),
		tool("architecture",
			"Architecture overview: targets, packages, folders with dependency direction, upward edges and cycles.",
			nil,
			map[string]any{"focus": str("Optional target, package or folder.")}),
		tool("dependency_cycles",
			"Circular import dependencies, with each edge's import line and what was scanned.",
			nil,
			map[string]any{
				"path":          str("Optional folder scope, e.g. src/."),
				"include_tests": map[string]any{"type": "boolean"},
			}),
	}
}
