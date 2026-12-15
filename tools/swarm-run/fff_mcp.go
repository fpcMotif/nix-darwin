package main

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"
)

const (
	fffCallTimeout  = 30 * time.Second
	fffStartTimeout = 10 * time.Second
)

var errFFFExited = errors.New("fff-mcp exited")

type fffServer struct {
	bin     string
	roots   repoResolver
	timeout time.Duration
	mu      sync.Mutex
	repos   map[string]*fffRepo
}

type fffRepo struct {
	mu    sync.Mutex
	child *fffChild
}

type fffChild struct {
	cmd     *exec.Cmd
	stdin   io.WriteCloser
	mu      sync.Mutex
	nextID  int
	pending map[int]chan fffReply
	exited  bool
}

type fffReply struct {
	ID     json.RawMessage `json:"id"`
	Method string          `json:"method"`
	Result json.RawMessage `json:"result"`
	Error  *rpcError       `json:"error"`
}

func cmdFFFMCP(args []string) (bool, error) {
	bin := "fff-mcp"
	pos, _, err := parseArgs(args, map[string]*string{"--bin": &bin})
	if err != nil {
		return false, err
	}
	if len(pos) > 0 {
		return false, fmt.Errorf("fff-mcp takes no positional arguments")
	}
	f := &fffServer{bin: bin, roots: newRepoResolver(), timeout: fffCallTimeout}
	defer f.close()
	r := stdinOverride
	if r == nil {
		r = os.Stdin
	}
	return false, f.server().serve(context.Background(), r, os.Stdout)
}

func (f *fffServer) server() *mcpServer {
	return &mcpServer{name: "fff", catalog: f.catalog, dispatch: f.call, concurrent: true}
}

func (f *fffServer) catalog() []mcpToolDef {
	tools, err := f.listTools()
	if err != nil {
		fmt.Fprintln(os.Stderr, "swarm-run fff-mcp: list tools:", err)
	}
	return tools
}

func (f *fffServer) listTools() ([]mcpToolDef, error) {
	dir, err := os.MkdirTemp("", "fff-tools-*")
	if err != nil {
		return nil, err
	}
	defer os.RemoveAll(dir)
	ctx, cancel := context.WithTimeout(context.Background(), fffStartTimeout)
	defer cancel()
	child, err := startFFF(ctx, f.bin, dir)
	if err != nil {
		return nil, err
	}
	defer child.stop()
	reply, err := child.request(ctx, "tools/list", map[string]any{})
	if err != nil {
		return nil, err
	}
	var listed struct {
		Tools []mcpToolDef `json:"tools"`
	}
	if err := json.Unmarshal(reply.Result, &listed); err != nil {
		return nil, err
	}
	for _, tool := range listed.Tools {
		properties, _ := tool.InputSchema["properties"].(map[string]any)
		if properties == nil {
			properties = map[string]any{}
			tool.InputSchema["properties"] = properties
		}
		properties["repo"] = repoProperty()
		required, _ := tool.InputSchema["required"].([]any)
		tool.InputSchema["required"] = append([]any{"repo"}, required...)
	}
	return listed.Tools, nil
}

func (f *fffServer) call(ctx context.Context, p mcpCallParams) mcpToolResult {
	args := map[string]any{}
	if len(p.Arguments) > 0 {
		if err := json.Unmarshal(p.Arguments, &args); err != nil {
			return mcpErrResult(fmt.Errorf("parse %s arguments: %w", p.Name, err))
		}
	}
	repo, _ := args["repo"].(string)
	delete(args, "repo")
	root, err := f.roots.resolve(repo, fffPathArgs(args)...)
	if err != nil {
		return mcpErrResult(err)
	}
	if repo != "" && filepath.Clean(strings.TrimSpace(repo)) != root {
		return mcpErrResult(fmt.Errorf("repo must be the checkout root %s; put the subfolder in path", root))
	}

	runCtx, cancel := context.WithTimeout(ctx, f.timeout)
	defer cancel()
	params := map[string]any{"name": p.Name, "arguments": args}
	var reply fffReply
	for range 2 {
		var child *fffChild
		if child, err = f.childFor(runCtx, root); err != nil {
			break
		}
		if reply, err = child.request(runCtx, "tools/call", params); !errors.Is(err, errFFFExited) {
			break
		}
	}
	if err != nil {
		return mcpErrResult(fmt.Errorf("fff %s failed for %s: %w; use bgrep or fd", p.Name, root, err))
	}
	var res mcpToolResult
	if err := json.Unmarshal(reply.Result, &res); err != nil {
		return mcpErrResult(fmt.Errorf("parse fff %s result: %w", p.Name, err))
	}
	for _, content := range res.Content {
		if strings.Contains(content.Text, "(0 indexed)") {
			return mcpErrResult(fmt.Errorf("fff indexed no files in %s, so this proves nothing; use bgrep or fd", root))
		}
	}
	return res
}

func fffPathArgs(args map[string]any) []string {
	var out []string
	for _, key := range []string{"path", "constraints"} {
		if value, ok := args[key].(string); ok {
			out = append(out, value)
		}
	}
	if paths, ok := args["paths"].([]any); ok {
		for _, path := range paths {
			if value, ok := path.(string); ok {
				out = append(out, value)
			}
		}
	}
	return out
}

func (f *fffServer) childFor(ctx context.Context, root string) (*fffChild, error) {
	f.mu.Lock()
	if f.repos == nil {
		f.repos = make(map[string]*fffRepo)
	}
	repo := f.repos[root]
	if repo == nil {
		repo = &fffRepo{}
		f.repos[root] = repo
	}
	f.mu.Unlock()

	repo.mu.Lock()
	defer repo.mu.Unlock()
	if repo.child != nil && !repo.child.hasExited() {
		return repo.child, nil
	}
	startCtx, cancel := context.WithTimeout(ctx, fffStartTimeout)
	defer cancel()
	child, err := startFFF(startCtx, f.bin, root)
	if err != nil {
		return nil, err
	}
	repo.child = child
	return child, nil
}

func (f *fffServer) close() {
	f.mu.Lock()
	defer f.mu.Unlock()
	for _, repo := range f.repos {
		repo.mu.Lock()
		if repo.child != nil {
			repo.child.stop()
		}
		repo.mu.Unlock()
	}
}

func startFFF(ctx context.Context, bin, root string) (*fffChild, error) {
	cmd := exec.Command(bin, "--no-update-check", "--idle-timeout-secs", "900", root)
	cmd.Dir = root
	cmd.Stderr = os.Stderr
	stdin, err := cmd.StdinPipe()
	if err != nil {
		return nil, err
	}
	stdout, err := cmd.StdoutPipe()
	if err != nil {
		return nil, err
	}
	if err := cmd.Start(); err != nil {
		return nil, err
	}
	c := &fffChild{cmd: cmd, stdin: stdin, pending: make(map[int]chan fffReply)}
	go c.read(stdout)
	_, err = c.request(ctx, "initialize", map[string]any{
		"protocolVersion": "2025-06-18",
		"capabilities":    map[string]any{},
		"clientInfo":      map[string]any{"name": "swarm-run", "version": "0.2.0"},
	})
	if err == nil {
		err = c.send(map[string]any{"jsonrpc": "2.0", "method": "notifications/initialized"})
	}
	if err != nil {
		c.stop()
		return nil, err
	}
	return c, nil
}

func (c *fffChild) read(stdout io.Reader) {
	br := bufio.NewReaderSize(stdout, 64*1024)
	for {
		line, err := br.ReadBytes('\n')
		var reply fffReply
		if json.Unmarshal(line, &reply) == nil && reply.Method == "" {
			if id, convErr := strconv.Atoi(string(reply.ID)); convErr == nil {
				c.mu.Lock()
				if waiter := c.pending[id]; waiter != nil {
					delete(c.pending, id)
					waiter <- reply
				}
				c.mu.Unlock()
			}
		}
		if err != nil {
			break
		}
	}
	c.mu.Lock()
	c.exited = true
	for id, waiter := range c.pending {
		delete(c.pending, id)
		close(waiter)
	}
	c.mu.Unlock()
	_ = c.cmd.Wait()
}

func (c *fffChild) request(ctx context.Context, method string, params any) (fffReply, error) {
	waiter := make(chan fffReply, 1)
	c.mu.Lock()
	if c.exited {
		c.mu.Unlock()
		return fffReply{}, errFFFExited
	}
	c.nextID++
	id := c.nextID
	c.pending[id] = waiter
	c.mu.Unlock()

	if err := c.send(map[string]any{"jsonrpc": "2.0", "id": id, "method": method, "params": params}); err != nil {
		return fffReply{}, errFFFExited
	}
	select {
	case reply, ok := <-waiter:
		if !ok {
			return fffReply{}, errFFFExited
		}
		if reply.Error != nil {
			return fffReply{}, errors.New(reply.Error.Message)
		}
		return reply, nil
	case <-ctx.Done():
		c.mu.Lock()
		delete(c.pending, id)
		c.mu.Unlock()
		return fffReply{}, fmt.Errorf("no answer to %s: %w", method, ctx.Err())
	}
}

func (c *fffChild) send(message any) error {
	raw, err := encodeCompactJSON(message)
	if err != nil {
		return err
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	_, err = c.stdin.Write(raw)
	return err
}

func (c *fffChild) hasExited() bool {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.exited
}

func (c *fffChild) stop() {
	_ = c.stdin.Close()
	_ = c.cmd.Process.Kill()
}
