package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"syscall"
	"time"
)

func main() {
	code := run(os.Args[1:])
	os.Exit(code)
}

func run(args []string) int {
	if len(args) == 0 || args[0] == "-h" || args[0] == "--help" {
		printUsage()
		return 0
	}

	sub := args[0]
	rest := args[1:]
	var err error
	var exitNonZero bool

	switch sub {
	case "dag":
		exitNonZero, err = cmdDAG(rest)
	case "fanout":
		exitNonZero, err = cmdFanout(rest)
	case "bench":
		exitNonZero, err = cmdBench(rest)
	case "cmd":
		exitNonZero, err = cmdParallel(rest)
	case "recon":
		exitNonZero, err = cmdRecon(rest)
	case "gate":
		exitNonZero, err = cmdGate(rest)
	case "spans":
		exitNonZero, err = cmdSpans(rest)
	case "verify":
		exitNonZero, err = cmdVerify(rest)
	case "query":
		exitNonZero, err = cmdCodeQuery(rest)
	case "edit":
		exitNonZero, err = cmdCodeEdit(rest)
	case "mcp":
		exitNonZero, err = cmdMCP(rest)
	case "fff-mcp":
		exitNonZero, err = cmdFFFMCP(rest)
	case "vesalius-mcp":
		exitNonZero, err = cmdVesaliusMCP(rest)
	default:
		err = fmt.Errorf("unknown subcommand %q", sub)
	}

	if err != nil {
		fmt.Fprintln(os.Stderr, "swarm-run:", err)
		return 1
	}
	if exitNonZero {
		return 1
	}
	return 0
}

func printUsage() {
	fmt.Fprintln(os.Stderr, "usage: swarm-run <dag|fanout|cmd|recon|spans|verify|gate|query|edit|mcp|fff-mcp|vesalius-mcp|bench> [flags]")
	fmt.Fprintln(os.Stderr, "  dag (<spec.json> | - | --spec '<json>') [--concurrency N] [--resume <state.json>] [--out-dir DIR]")
	fmt.Fprintln(os.Stderr, "  fanout (<manifest.json> | - | --spec '<json>') [--concurrency N] [--max-retries K] [--resume <state.json>] [--out-dir DIR]")
	fmt.Fprintln(os.Stderr, "  cmd [--concurrency N] [--timeout-ms T] [--max-output-bytes B] [--out-dir DIR] [--cwd DIR] [--named] [--compact] <cmd1> [<cmd2> ...]")
	fmt.Fprintln(os.Stderr, "  recon [DIR] [--files f1,f2,...] [--max-bytes B]")
	fmt.Fprintln(os.Stderr, "  spans [--dir DIR] [--grep PAT] [--context N] [--max-lines-full L] [--max-bytes B] [<file[:start[:end]]> ...]")
	fmt.Fprintln(os.Stderr, "  verify [DIR] [--plan] [--with-tests] [--changed] [--only id1,id2] [--concurrency N] [--timeout-ms T] [--out-dir DIR]")
	fmt.Fprintln(os.Stderr, "  gate (<spec.json> | - | --spec '<json>') [--concurrency N] [--out-dir DIR]")
	fmt.Fprintln(os.Stderr, "  query (<spec.json> | - | --spec '<json>') [--max-bytes B]")
	fmt.Fprintln(os.Stderr, "  edit (<spec.json> | - | --spec '<json>')")
	fmt.Fprintln(os.Stderr, "  mcp [--cwd DIR]")
	fmt.Fprintln(os.Stderr, "  fff-mcp [--bin PATH]")
	fmt.Fprintln(os.Stderr, "  vesalius-mcp [--bin PATH]")
	fmt.Fprintln(os.Stderr, "  bench [--tasks N] [--work-ms M] [--concurrency C]")
}

func defaultConcurrency() int {
	n := runtime.NumCPU() * 2
	if n < 16 {
		return 16
	}
	return n
}

var stdinOverride io.Reader

func parseArgs(args []string, valueFlags map[string]*string) ([]string, map[string]bool, error) {
	return parseArgsWithBools(args, valueFlags, nil)
}

func parseArgsWithBools(args []string, valueFlags map[string]*string, boolFlags map[string]*bool) ([]string, map[string]bool, error) {
	positional := make([]string, 0, len(args))
	seen := make(map[string]bool, len(valueFlags)+len(boolFlags))
	for i := 0; i < len(args); i++ {
		arg := args[i]
		if arg == "--" {
			positional = append(positional, args[i+1:]...)
			break
		}
		if !strings.HasPrefix(arg, "--") {
			positional = append(positional, arg)
			continue
		}
		name := arg
		var val string
		hasEq := false
		if idx := strings.IndexByte(arg, '='); idx >= 0 {
			name = arg[:idx]
			val = arg[idx+1:]
			hasEq = true
		}
		if bptr, isBool := boolFlags[name]; isBool {
			if hasEq {
				b, err := strconv.ParseBool(val)
				if err != nil {
					return nil, nil, fmt.Errorf("invalid boolean for %s: %q", name, val)
				}
				*bptr = b
			} else {
				*bptr = true
			}
			seen[name] = true
			continue
		}
		ptr, ok := valueFlags[name]
		if !ok {
			return nil, nil, fmt.Errorf("unknown flag %q", name)
		}
		if !hasEq {
			if i+1 >= len(args) {
				return nil, nil, fmt.Errorf("%s requires a value", name)
			}
			i++
			val = args[i]
		}
		*ptr = val
		seen[name] = true
	}
	return positional, seen, nil
}

func readPathOrStdin(path string) ([]byte, string, error) {
	if path == "-" {
		r := stdinOverride
		if r == nil {
			r = os.Stdin
		}
		data, err := io.ReadAll(r)
		if err != nil {
			return nil, "stdin", err
		}
		return data, "stdin", nil
	}
	data, err := os.ReadFile(path)
	return data, path, err
}

func readSpecBytes(pos []string, specInline string, specSet bool, cmdName, argName string) ([]byte, string, error) {
	if specSet {
		if len(pos) > 0 {
			return nil, "", fmt.Errorf("%s cannot combine positional %s with --spec", cmdName, argName)
		}
		if strings.TrimSpace(specInline) == "" {
			return nil, "", fmt.Errorf("%s --spec is empty", cmdName)
		}
		return []byte(specInline), "--spec", nil
	}
	if len(pos) != 1 {
		return nil, "", fmt.Errorf("%s requires <%s>, -, or --spec", cmdName, argName)
	}
	return readPathOrStdin(pos[0])
}

func parsePositiveInt(raw, flagName string) (int, error) {
	v, err := strconv.Atoi(raw)
	if err != nil || v <= 0 {
		return 0, fmt.Errorf("%s must be a positive integer", flagName)
	}
	return v, nil
}

func parseNonNegInt(raw, flagName string) (int, error) {
	v, err := strconv.Atoi(raw)
	if err != nil || v < 0 {
		return 0, fmt.Errorf("%s must be a non-negative integer", flagName)
	}
	return v, nil
}

func resolvePath(baseDir, p string) string {
	if p == "" || filepath.IsAbs(p) || baseDir == "" {
		return p
	}
	return filepath.Join(baseDir, p)
}

func safeFilename(id string) string {
	r := strings.NewReplacer("/", "_", "\\", "_", "..", "_", "\x00", "_")
	cleaned := r.Replace(id)
	if cleaned == "" || cleaned == "." {
		return "task"
	}
	return cleaned
}

func prepareOutDir(dir string) (string, bool, error) {
	if dir != "" {
		if err := os.MkdirAll(dir, 0o755); err != nil {
			return "", false, err
		}
		return dir, false, nil
	}
	tmp, err := os.MkdirTemp("", "swarm-run-*")
	if err != nil {
		return "", false, err
	}
	return tmp, true, nil
}

func mergeEnv(extra map[string]string) []string {
	if len(extra) == 0 {
		return os.Environ()
	}
	base := os.Environ()
	merged := make([]string, 0, len(base)+len(extra))
	overridden := make(map[string]struct{}, len(extra))
	for k := range extra {
		overridden[k] = struct{}{}
	}
	for _, entry := range base {
		if idx := strings.IndexByte(entry, '='); idx >= 0 {
			if _, ok := overridden[entry[:idx]]; ok {
				continue
			}
		}
		merged = append(merged, entry)
	}
	for k, v := range extra {
		merged = append(merged, k+"="+v)
	}
	return merged
}

func runShellCmd(ctx context.Context, command, cwd string, env map[string]string, timeoutMS int, logPath string, appendLog bool) error {
	runCtx := ctx
	var cancel context.CancelFunc
	if timeoutMS > 0 {
		runCtx, cancel = context.WithTimeout(ctx, time.Duration(timeoutMS)*time.Millisecond)
		defer cancel()
	}

	flags := os.O_CREATE | os.O_WRONLY
	if appendLog {
		flags |= os.O_APPEND
	} else {
		flags |= os.O_TRUNC
	}
	logFile, err := os.OpenFile(logPath, flags, 0o644)
	if err != nil {
		return fmt.Errorf("open log %s: %w", logPath, err)
	}
	defer logFile.Close()

	if appendLog {
		_, _ = fmt.Fprintln(logFile, "---")
	}

	cmd := exec.CommandContext(runCtx, "sh", "-c", command)
	if cwd != "" {
		cmd.Dir = cwd
	}
	cmd.Env = mergeEnv(env)
	cmd.Stdout = logFile
	cmd.Stderr = logFile
	cmd.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
	cmd.WaitDelay = 200 * time.Millisecond
	cmd.Cancel = func() error {
		if cmd.Process != nil {
			return syscall.Kill(-cmd.Process.Pid, syscall.SIGKILL)
		}
		return nil
	}

	if err := cmd.Run(); err != nil {
		if errors.Is(runCtx.Err(), context.DeadlineExceeded) {
			return fmt.Errorf("command timed out after %dms", timeoutMS)
		}
		return err
	}
	return nil
}

func writeJSONAtomic(path string, v any) error {
	if path == "" {
		return nil
	}
	dir := filepath.Dir(path)
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return err
	}
	var buf bytes.Buffer
	enc := json.NewEncoder(&buf)
	enc.SetEscapeHTML(false)
	enc.SetIndent("", "  ")
	if err := enc.Encode(v); err != nil {
		return err
	}
	tmp, err := os.CreateTemp(dir, ".swarm-run-*.tmp")
	if err != nil {
		return err
	}
	tmpName := tmp.Name()
	if _, err := tmp.Write(buf.Bytes()); err != nil {
		tmp.Close()
		os.Remove(tmpName)
		return err
	}
	if err := tmp.Close(); err != nil {
		os.Remove(tmpName)
		return err
	}
	if err := os.Rename(tmpName, path); err != nil {
		os.Remove(tmpName)
		return err
	}
	return nil
}

func encodeCompactJSON(v any) ([]byte, error) {
	var buf bytes.Buffer
	enc := json.NewEncoder(&buf)
	enc.SetEscapeHTML(false)
	if err := enc.Encode(v); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}

func emitCompactJSON(v any) error {
	enc := json.NewEncoder(os.Stdout)
	enc.SetEscapeHTML(false)
	return enc.Encode(v)
}

func computeSpeedup(sumNS, wallNS int64) float64 {
	if sumNS <= 0 || wallNS <= 0 {
		return 1.0
	}
	ratio := float64(sumNS) / float64(wallNS)
	if math.IsNaN(ratio) || math.IsInf(ratio, 0) {
		return 1.0
	}
	return math.Round(ratio*100) / 100
}
