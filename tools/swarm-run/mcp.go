package main

import (
	"bufio"
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
)

type rpcRequest struct {
	JSONRPC string          `json:"jsonrpc"`
	ID      json.RawMessage `json:"id,omitempty"`
	Method  string          `json:"method"`
	Params  json.RawMessage `json:"params,omitempty"`
}

type rpcError struct {
	Code    int    `json:"code"`
	Message string `json:"message"`
}

type rpcResponse struct {
	JSONRPC string          `json:"jsonrpc"`
	ID      json.RawMessage `json:"id"`
	Result  any             `json:"result,omitempty"`
	Error   *rpcError       `json:"error,omitempty"`
}

type mcpToolDef struct {
	Name        string         `json:"name"`
	Description string         `json:"description"`
	InputSchema map[string]any `json:"inputSchema"`
}

type mcpCallParams struct {
	Name      string          `json:"name"`
	Arguments json.RawMessage `json:"arguments"`
}

type mcpTextContent struct {
	Type string `json:"type"`
	Text string `json:"text"`
}

type mcpToolResult struct {
	Content []mcpTextContent `json:"content"`
	IsError bool             `json:"isError,omitempty"`
}

type mcpCheckCommand struct {
	ID      string `json:"id,omitempty"`
	Command string `json:"command"`
}

type mcpCheckArgs struct {
	Cwd         string            `json:"cwd,omitempty"`
	Commands    []mcpCheckCommand `json:"commands"`
	Concurrency int               `json:"concurrency,omitempty"`
	TimeoutMS   int               `json:"timeout_ms,omitempty"`
}

type mcpServer struct {
	defaultCwd string
	useFramed  bool
	name       string
	catalog    func() []mcpToolDef
	dispatch   func(context.Context, mcpCallParams) mcpToolResult
	concurrent bool
	writeMu    sync.Mutex
}

func newCodeServer(cwd string) *mcpServer {
	s := &mcpServer{defaultCwd: cwd, name: "swarm-run-code", catalog: mcpToolCatalog}
	s.dispatch = s.dispatchTool
	return s
}

func cmdMCP(args []string) (bool, error) {
	var cwd string
	pos, _, err := parseArgs(args, map[string]*string{
		"--cwd": &cwd,
	})
	if err != nil {
		return false, err
	}
	if len(pos) > 0 {
		return false, fmt.Errorf("mcp takes no positional arguments")
	}
	if cwd == "" {
		cwd, _ = os.Getwd()
	}
	r := stdinOverride
	if r == nil {
		r = os.Stdin
	}
	srv := newCodeServer(cwd)
	return false, srv.serve(context.Background(), r, os.Stdout)
}

func (s *mcpServer) serve(ctx context.Context, r io.Reader, w io.Writer) error {
	br := bufio.NewReaderSize(r, 64*1024)
	var calls sync.WaitGroup
	defer calls.Wait()
	for {
		payload, framed, err := readRPCMessage(br)
		if err != nil {
			if err == io.EOF {
				return nil
			}
			return err
		}
		if len(payload) == 0 {
			continue
		}
		if framed {
			s.writeMu.Lock()
			s.useFramed = true
			s.writeMu.Unlock()
		}
		var req rpcRequest
		if err := json.Unmarshal(payload, &req); err != nil {
			continue
		}
		if len(req.ID) == 0 || string(req.ID) == "null" {
			continue
		}
		if s.concurrent && req.Method == "tools/call" {
			calls.Add(1)
			go func() {
				defer calls.Done()
				_ = s.writeResponse(w, s.handleRequest(ctx, req))
			}()
			continue
		}
		resp := s.handleRequest(ctx, req)
		if err := s.writeResponse(w, resp); err != nil {
			return err
		}
	}
}

func readRPCMessage(br *bufio.Reader) ([]byte, bool, error) {
	for {
		b, err := br.Peek(1)
		if err != nil {
			return nil, false, err
		}
		if b[0] == ' ' || b[0] == '\t' || b[0] == '\r' || b[0] == '\n' {
			_, _ = br.ReadByte()
			continue
		}
		if b[0] == '{' || b[0] == '[' {
			line, err := br.ReadBytes('\n')
			if err != nil && err != io.EOF {
				return nil, false, err
			}
			trimmed := strings.TrimSpace(string(line))
			if trimmed == "" && err == io.EOF {
				return nil, false, io.EOF
			}
			return []byte(trimmed), false, nil
		}
		contentLen := -1
		for {
			hdrLine, err := br.ReadString('\n')
			if err != nil {
				return nil, true, err
			}
			trimmed := strings.TrimRight(hdrLine, "\r\n")
			if trimmed == "" {
				break
			}
			if idx := strings.IndexByte(trimmed, ':'); idx >= 0 {
				k := strings.ToLower(strings.TrimSpace(trimmed[:idx]))
				v := strings.TrimSpace(trimmed[idx+1:])
				if k == "content-length" {
					if n, nerr := strconv.Atoi(v); nerr == nil && n >= 0 {
						contentLen = n
					}
				}
			}
		}
		if contentLen < 0 {
			return nil, true, fmt.Errorf("missing Content-Length header")
		}
		body := make([]byte, contentLen)
		if _, err := io.ReadFull(br, body); err != nil {
			return nil, true, err
		}
		return body, true, nil
	}
}

func (s *mcpServer) writeResponse(w io.Writer, resp rpcResponse) error {
	raw, err := encodeCompactJSON(resp)
	if err != nil {
		return err
	}
	raw = bytes.TrimRight(raw, "\r\n")
	s.writeMu.Lock()
	defer s.writeMu.Unlock()
	if s.useFramed {
		if _, err := fmt.Fprintf(w, "Content-Length: %d\r\n\r\n", len(raw)); err != nil {
			return err
		}
		_, err = w.Write(raw)
		return err
	}
	raw = append(raw, '\n')
	_, err = w.Write(raw)
	return err
}

func (s *mcpServer) handleRequest(ctx context.Context, req rpcRequest) rpcResponse {
	switch req.Method {
	case "initialize":
		s.captureInitRoot(req.Params)
		return rpcResponse{
			JSONRPC: "2.0",
			ID:      req.ID,
			Result: map[string]any{
				"protocolVersion": "2024-11-05",
				"capabilities": map[string]any{
					"tools": map[string]any{},
				},
				"serverInfo": map[string]any{
					"name":    s.name,
					"version": "0.2.0",
				},
			},
		}
	case "ping":
		return rpcResponse{
			JSONRPC: "2.0",
			ID:      req.ID,
			Result:  map[string]any{},
		}
	case "tools/list":
		return rpcResponse{
			JSONRPC: "2.0",
			ID:      req.ID,
			Result: map[string]any{
				"tools": s.catalog(),
			},
		}
	case "tools/call":
		var p mcpCallParams
		if err := json.Unmarshal(req.Params, &p); err != nil {
			return rpcResponse{
				JSONRPC: "2.0",
				ID:      req.ID,
				Error:   &rpcError{Code: -32602, Message: "invalid tools/call params"},
			}
		}
		res := s.dispatch(ctx, p)
		return rpcResponse{
			JSONRPC: "2.0",
			ID:      req.ID,
			Result:  res,
		}
	default:
		return rpcResponse{
			JSONRPC: "2.0",
			ID:      req.ID,
			Error:   &rpcError{Code: -32601, Message: "method not found: " + req.Method},
		}
	}
}

func (s *mcpServer) captureInitRoot(raw json.RawMessage) {
	if len(raw) == 0 {
		return
	}
	var p struct {
		RootURI          string `json:"rootUri"`
		RootPath         string `json:"rootPath"`
		WorkspaceFolders []struct {
			URI string `json:"uri"`
		} `json:"workspaceFolders"`
	}
	if err := json.Unmarshal(raw, &p); err != nil {
		return
	}
	uri := p.RootURI
	if uri == "" && len(p.WorkspaceFolders) > 0 {
		uri = p.WorkspaceFolders[0].URI
	}
	if strings.HasPrefix(uri, "file://") {
		if u, err := url.Parse(uri); err == nil && u.Path != "" {
			if info, serr := os.Stat(u.Path); serr == nil && info.IsDir() {
				s.defaultCwd = filepath.Clean(u.Path)
				return
			}
		}
	}
	if p.RootPath != "" {
		if info, serr := os.Stat(p.RootPath); serr == nil && info.IsDir() {
			s.defaultCwd = filepath.Clean(p.RootPath)
		}
	}
}

func (s *mcpServer) dispatchTool(ctx context.Context, p mcpCallParams) mcpToolResult {
	switch p.Name {
	case "code_query":
		var spec CodeQuerySpec
		if err := json.Unmarshal(p.Arguments, &spec); err != nil {
			return mcpErrResult(fmt.Errorf("parse code_query arguments: %w", err))
		}
		var err error
		if spec.Cwd, err = s.cwdFor(spec.Cwd); err != nil {
			return mcpErrResult(err)
		}
		rep, err := RunCodeQuery(ctx, spec)
		if err != nil {
			return mcpErrResult(err)
		}
		raw, err := encodeCompactJSON(rep)
		if err != nil {
			return mcpErrResult(err)
		}
		return mcpToolResult{Content: []mcpTextContent{{Type: "text", Text: string(raw)}}}

	case "code_edit":
		var spec CodeEditSpec
		if err := json.Unmarshal(p.Arguments, &spec); err != nil {
			return mcpErrResult(fmt.Errorf("parse code_edit arguments: %w", err))
		}
		var err error
		if spec.Cwd, err = s.cwdFor(spec.Cwd); err != nil {
			return mcpErrResult(err)
		}
		rep, err := RunCodeEdit(ctx, spec)
		if err != nil {
			return mcpErrResult(err)
		}
		raw, err := encodeCompactJSON(rep)
		if err != nil {
			return mcpErrResult(err)
		}
		return mcpToolResult{
			Content: []mcpTextContent{{Type: "text", Text: string(raw)}},
			IsError: !rep.Complete,
		}

	case "code_check":
		var args mcpCheckArgs
		if err := json.Unmarshal(p.Arguments, &args); err != nil {
			return mcpErrResult(fmt.Errorf("parse code_check arguments: %w", err))
		}
		if len(args.Commands) == 0 || len(args.Commands) > 12 {
			return mcpErrResult(fmt.Errorf("code_check requires 1..12 commands"))
		}
		cwd, err := s.cwdFor(args.Cwd)
		if err != nil {
			return mcpErrResult(err)
		}
		items := make([]CmdItem, len(args.Commands))
		for i, c := range args.Commands {
			id := strings.TrimSpace(c.ID)
			if id == "" {
				id = fmt.Sprintf("c%d", i+1)
			}
			items[i] = CmdItem{ID: id, Command: c.Command}
		}
		timeoutMS := args.TimeoutMS
		if timeoutMS <= 0 {
			timeoutMS = 60000
		}
		if timeoutMS > 150000 {
			timeoutMS = 150000
		}
		summary, err := RunCmdParallel(ctx, items, cmdParallelOptions{
			Concurrency:    args.Concurrency,
			TimeoutMS:      timeoutMS,
			MaxOutputBytes: 2048,
			Compact:        true,
			Cwd:            cwd,
		})
		if err != nil {
			return mcpErrResult(err)
		}
		raw, err := encodeCompactJSON(summary)
		if err != nil {
			return mcpErrResult(err)
		}
		return mcpToolResult{
			Content: []mcpTextContent{{Type: "text", Text: string(raw)}},
			IsError: !summary.CompletenessOK,
		}

	default:
		return mcpErrResult(fmt.Errorf("unknown tool %q", p.Name))
	}
}

func (s *mcpServer) cwdFor(requested string) (string, error) {
	if cwd := strings.TrimSpace(requested); cwd != "" {
		return cwd, nil
	}
	home, _ := os.UserHomeDir()
	if isBroadDir(home, filepath.Clean(s.defaultCwd)) {
		return "", fmt.Errorf("pass cwd as the absolute workspace root")
	}
	return s.defaultCwd, nil
}

func mcpErrResult(err error) mcpToolResult {
	return mcpToolResult{
		Content: []mcpTextContent{{Type: "text", Text: err.Error()}},
		IsError: true,
	}
}

func mcpToolCatalog() []mcpToolDef {
	return []mcpToolDef{
		{
			Name:        "code_query",
			Description: "Batch 1..20 parallel codebase queries across vesalius (TS/Swift), codedb (callgraph/symbols), Go AST/skeleton outlines, bgrep/fff text & file search, and read-only jj/git status under an 8.8 KB inline budget.",
			InputSchema: map[string]any{
				"type": "object",
				"properties": map[string]any{
					"cwd":       map[string]any{"type": "string", "description": "Workspace root directory."},
					"max_bytes": map[string]any{"type": "integer", "description": "Maximum UTF-8 response bytes (default 8800)."},
					"queries": map[string]any{
						"type": "array",
						"items": map[string]any{
							"type": "object",
							"properties": map[string]any{
								"id":       map[string]any{"type": "string"},
								"kind":     map[string]any{"type": "string", "enum": []string{"outline", "symbol", "callers", "impact", "feature", "text", "files", "vcs"}},
								"target":   map[string]any{"type": "string"},
								"paths":    map[string]any{"type": "array", "items": map[string]any{"type": "string"}},
								"glob":     map[string]any{"type": "string"},
								"max_hits": map[string]any{"type": "integer"},
							},
							"required": []string{"kind"},
						},
					},
				},
				"required": []string{"queries"},
			},
		},
		{
			Name:        "code_edit",
			Description: "Apply atomic multi-file exact hunk edits or file creations across up to 50 files in one call, with optional inline verify command.",
			InputSchema: map[string]any{
				"type": "object",
				"properties": map[string]any{
					"cwd":               map[string]any{"type": "string"},
					"dry_run":           map[string]any{"type": "boolean"},
					"best_effort":       map[string]any{"type": "boolean"},
					"verify":            map[string]any{"type": "string"},
					"verify_timeout_ms": map[string]any{"type": "integer"},
					"edits": map[string]any{
						"type": "array",
						"items": map[string]any{
							"type": "object",
							"properties": map[string]any{
								"path":      map[string]any{"type": "string"},
								"create":    map[string]any{"type": "string"},
								"overwrite": map[string]any{"type": "boolean"},
								"hunks": map[string]any{
									"type": "array",
									"items": map[string]any{
										"type": "object",
										"properties": map[string]any{
											"target":      map[string]any{"type": "string"},
											"replacement": map[string]any{"type": "string"},
											"start_line":  map[string]any{"type": "integer"},
											"end_line":    map[string]any{"type": "integer"},
											"replace_all": map[string]any{"type": "boolean"},
										},
										"required": []string{"target", "replacement"},
									},
								},
							},
							"required": []string{"path"},
						},
					},
				},
				"required": []string{"edits"},
			},
		},
		{
			Name:        "code_check",
			Description: "Run 1..12 non-interactive build, lint, or test commands concurrently with CI=1, 1-line passing summaries, and Head-Tail failure folding under 8.8 KB.",
			InputSchema: map[string]any{
				"type": "object",
				"properties": map[string]any{
					"cwd":         map[string]any{"type": "string"},
					"concurrency": map[string]any{"type": "integer"},
					"timeout_ms":  map[string]any{"type": "integer"},
					"commands": map[string]any{
						"type": "array",
						"items": map[string]any{
							"type": "object",
							"properties": map[string]any{
								"id":      map[string]any{"type": "string"},
								"command": map[string]any{"type": "string"},
							},
							"required": []string{"command"},
						},
					},
				},
				"required": []string{"commands"},
			},
		},
	}
}
