package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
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
	fmt.Fprintln(os.Stderr, "usage: swarm-run <dag|fanout|bench> [flags]")
	fmt.Fprintln(os.Stderr, "  dag <spec.json> [--concurrency N] [--resume <state.json>] [--out-dir DIR]")
	fmt.Fprintln(os.Stderr, "  fanout <manifest.json> [--concurrency N] [--max-retries K] [--resume <state.json>] [--out-dir DIR]")
	fmt.Fprintln(os.Stderr, "  bench [--tasks N] [--work-ms M] [--concurrency C]")
}

func defaultConcurrency() int {
	n := runtime.NumCPU() * 2
	if n < 16 {
		return 16
	}
	return n
}

func parseArgs(args []string, valueFlags map[string]*string) ([]string, map[string]bool, error) {
	positional := make([]string, 0, len(args))
	seen := make(map[string]bool, len(valueFlags))
	for i := 0; i < len(args); i++ {
		arg := args[i]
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
