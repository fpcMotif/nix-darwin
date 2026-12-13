package main

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"strings"
	"testing"
)

func TestDAGValidationErrors(t *testing.T) {
	cases := []struct {
		name string
		spec DAGSpec
	}{
		{
			name: "empty tasks",
			spec: DAGSpec{Tasks: nil},
		},
		{
			name: "duplicate id",
			spec: DAGSpec{Tasks: []TaskSpec{
				{ID: "a", Cmd: "true"},
				{ID: "a", Cmd: "true"},
			}},
		},
		{
			name: "missing dep",
			spec: DAGSpec{Tasks: []TaskSpec{
				{ID: "a", Deps: []string{"nope"}, Cmd: "true"},
			}},
		},
		{
			name: "self cycle",
			spec: DAGSpec{Tasks: []TaskSpec{
				{ID: "a", Deps: []string{"a"}, Cmd: "true"},
			}},
		},
		{
			name: "two-node cycle",
			spec: DAGSpec{Tasks: []TaskSpec{
				{ID: "a", Deps: []string{"b"}, Cmd: "true"},
				{ID: "b", Deps: []string{"a"}, Cmd: "true"},
			}},
		},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			if _, err := ValidateDAG(tc.spec); err == nil {
				t.Fatalf("expected validation error for %s, got nil", tc.name)
			}
		})
	}
}

func TestDAGWaveOrderingAndParallelGating(t *testing.T) {
	dir := t.TempDir()
	trace := filepath.Join(dir, "trace.log")

	spec := DAGSpec{
		Tasks: []TaskSpec{
			{
				ID:                "a",
				Cmd:               fmt.Sprintf("printf 'a_start\n' >> '%s' && sleep 0.04 && printf 'a_done\n' >> '%s' && printf ok > '%s/a.out'", trace, trace, dir),
				RequiredArtifacts: []string{filepath.Join(dir, "a.out")},
			},
			{
				ID:                "b",
				Deps:              []string{"a"},
				Cmd:               fmt.Sprintf("test -f '%s/a.out' && printf 'b_run\n' >> '%s' && printf ok > '%s/b.out'", dir, trace, dir),
				RequiredArtifacts: []string{filepath.Join(dir, "b.out")},
			},
			{
				ID:                "c",
				Deps:              []string{"a"},
				Cmd:               fmt.Sprintf("printf 'c_start\n' >> '%s' && sleep 0.05 && printf 'c_done\n' >> '%s' && printf ok > '%s/c.out'", trace, trace, dir),
				RequiredArtifacts: []string{filepath.Join(dir, "c.out")},
			},
			{
				ID:                "d",
				Deps:              []string{"a"},
				Cmd:               fmt.Sprintf("printf 'd_start\n' >> '%s' && sleep 0.05 && printf 'd_done\n' >> '%s' && printf ok > '%s/d.out'", trace, trace, dir),
				RequiredArtifacts: []string{filepath.Join(dir, "d.out")},
			},
		},
	}

	summary, err := RunDAG(context.Background(), spec, dagOptions{
		Concurrency: 4,
		OutDir:      filepath.Join(dir, "logs"),
	})
	if err != nil {
		t.Fatalf("RunDAG error: %v", err)
	}
	if !summary.CompletenessOK || summary.Failed != 0 || summary.Passed != 4 {
		t.Fatalf("unexpected summary: %+v", summary)
	}

	raw, err := os.ReadFile(trace)
	if err != nil {
		t.Fatalf("read trace: %v", err)
	}
	lines := strings.Split(strings.TrimSpace(string(raw)), "\n")
	pos := make(map[string]int, len(lines))
	for i, line := range lines {
		pos[line] = i
	}
	if pos["a_done"] >= pos["b_run"] {
		t.Fatalf("b ran before a completed: %v", lines)
	}
	if pos["a_done"] >= pos["c_start"] || pos["a_done"] >= pos["d_start"] {
		t.Fatalf("c/d started before a completed: %v", lines)
	}
	if pos["c_start"] >= pos["d_done"] || pos["d_start"] >= pos["c_done"] {
		t.Fatalf("expected c and d to overlap in parallel, got order %v", lines)
	}
}

func TestDAGCompletenessArtifactsAndVerifyCmd(t *testing.T) {
	dir := t.TempDir()
	workDir := filepath.Join(dir, "work")
	if err := os.MkdirAll(filepath.Join(workDir, "sub"), 0o755); err != nil {
		t.Fatal(err)
	}

	spec := DAGSpec{
		Tasks: []TaskSpec{
			{
				ID:         "cwd_ok",
				Cwd:        workDir,
				Cmd:        "printf hello > sub/out.txt",
				OutputFile: "sub/out.txt",
				VerifyCmd:  "grep -q hello sub/out.txt",
			},
			{
				ID:                "missing_art",
				Cmd:               "true",
				RequiredArtifacts: []string{filepath.Join(dir, "never_created.txt")},
			},
			{
				ID:                "empty_art",
				Cmd:               fmt.Sprintf(": > '%s/empty.txt'", dir),
				RequiredArtifacts: []string{filepath.Join(dir, "empty.txt")},
			},
			{
				ID:                "verify_fails",
				Cmd:               fmt.Sprintf("printf ok > '%s/v.txt'", dir),
				VerifyCmd:         "exit 1",
				RequiredArtifacts: []string{filepath.Join(dir, "v.txt")},
			},
		},
	}

	summary, err := RunDAG(context.Background(), spec, dagOptions{
		Concurrency: 4,
		OutDir:      filepath.Join(dir, "logs"),
	})
	if err != nil {
		t.Fatalf("RunDAG error: %v", err)
	}
	if summary.CompletenessOK {
		t.Fatalf("expected completeness_ok=false, got true")
	}
	if summary.Passed != 1 || summary.Failed != 3 {
		t.Fatalf("expected 1 passed and 3 failed, got passed=%d failed=%d", summary.Passed, summary.Failed)
	}
	if len(summary.MissingArtifacts) != 2 {
		t.Fatalf("expected 2 missing artifacts, got %v", summary.MissingArtifacts)
	}
}

func TestDAGRetryAndResumeShardOnlyRecovery(t *testing.T) {
	dir := t.TempDir()
	stateFile := filepath.Join(dir, "state.json")
	counterA := filepath.Join(dir, "a.runs")
	counterB := filepath.Join(dir, "b.runs")
	attemptRetry := filepath.Join(dir, "retry.count")
	flagFail := filepath.Join(dir, "b.should_fail")
	if err := os.WriteFile(flagFail, []byte("1"), 0o644); err != nil {
		t.Fatal(err)
	}

	spec := DAGSpec{
		Tasks: []TaskSpec{
			{
				ID:                "a",
				Cmd:               fmt.Sprintf("printf x >> '%s' && printf ok > '%s/a.out'", counterA, dir),
				RequiredArtifacts: []string{filepath.Join(dir, "a.out")},
			},
			{
				ID:                "b",
				Deps:              []string{"a"},
				Cmd:               fmt.Sprintf("printf x >> '%s' && if [ -f '%s' ]; then exit 1; fi && printf ok > '%s/b.out'", counterB, flagFail, dir),
				RequiredArtifacts: []string{filepath.Join(dir, "b.out")},
			},
			{
				ID:                "c",
				Deps:              []string{"b"},
				Cmd:               fmt.Sprintf("printf ok > '%s/c.out'", dir),
				RequiredArtifacts: []string{filepath.Join(dir, "c.out")},
			},
			{
				ID:                "flaky",
				Retries:           2,
				Cmd:               fmt.Sprintf("printf x >> '%s' && n=$(wc -c < '%s' | tr -d ' ') && [ \"$n\" -ge 2 ] && printf ok > '%s/flaky.out'", attemptRetry, attemptRetry, dir),
				RequiredArtifacts: []string{filepath.Join(dir, "flaky.out")},
			},
		},
	}

	first, err := RunDAG(context.Background(), spec, dagOptions{
		Concurrency: 4,
		ResumePath:  stateFile,
		OutDir:      filepath.Join(dir, "logs1"),
	})
	if err != nil {
		t.Fatalf("first RunDAG error: %v", err)
	}
	if first.CompletenessOK || first.Passed != 2 || first.Failed != 2 || first.Retried != 1 {
		t.Fatalf("unexpected first run summary: %+v", first)
	}
	if first.Tasks[2].Attempts != 0 || first.Tasks[2].Status != "FAIL" {
		t.Fatalf("expected downstream c blocked with 0 attempts, got %+v", first.Tasks[2])
	}

	if err := os.Remove(flagFail); err != nil {
		t.Fatal(err)
	}

	second, err := RunDAG(context.Background(), spec, dagOptions{
		Concurrency: 4,
		ResumePath:  stateFile,
		OutDir:      filepath.Join(dir, "logs2"),
	})
	if err != nil {
		t.Fatalf("second RunDAG error: %v", err)
	}
	if !second.CompletenessOK || second.Failed != 0 || second.Cached != 2 || second.Passed != 2 {
		t.Fatalf("unexpected second run summary: %+v", second)
	}

	aRuns, err := os.ReadFile(counterA)
	if err != nil {
		t.Fatal(err)
	}
	if string(aRuns) != "x" {
		t.Fatalf("expected cached task a to run only once across resume, ran %d times", len(aRuns))
	}

	if err := os.Remove(filepath.Join(dir, "a.out")); err != nil {
		t.Fatal(err)
	}
	third, err := RunDAG(context.Background(), spec, dagOptions{
		Concurrency: 4,
		ResumePath:  stateFile,
		OutDir:      filepath.Join(dir, "logs3"),
	})
	if err != nil {
		t.Fatalf("third RunDAG error: %v", err)
	}
	if !third.CompletenessOK || third.Cached != 1 || third.Passed != 3 {
		t.Fatalf("expected deleted upstream artifact to rerun a,b,c while caching flaky: %+v", third)
	}
}

func TestFanoutSchemaValidationRetryAndCoverage(t *testing.T) {
	dir := t.TempDir()
	ws := filepath.Join(dir, "ws")
	if err := os.MkdirAll(ws, 0o755); err != nil {
		t.Fatal(err)
	}
	inFile := filepath.Join(ws, "input.txt")
	if err := os.WriteFile(inFile, []byte("data"), 0o644); err != nil {
		t.Fatal(err)
	}

	s1Counter := filepath.Join(dir, "s1.count")
	s2Attempts := filepath.Join(dir, "s2.attempts")
	script := filepath.Join(dir, "worker.sh")
	scriptBody := fmt.Sprintf(`#!/bin/sh
set -eu
id="$1"
out="$2"
case "$id" in
  s1)
    printf x >> '%s'
    printf '{"id":"s1","score":10}\n' > "$out"
    ;;
  s2)
    printf x >> '%s'
    n=$(wc -c < '%s' | tr -d ' ')
    if [ "$n" -eq 1 ]; then
      printf '{malformed' > "$out"
    else
      printf '{"id":"s2","score":20}\n' > "$out"
    fi
    ;;
  s3)
    printf '{"id":"s3","score":null}\n' > "$out"
    ;;
  s4)
    ;;
esac
`, s1Counter, s2Attempts, s2Attempts)
	if err := os.WriteFile(script, []byte(scriptBody), 0o755); err != nil {
		t.Fatal(err)
	}

	manifest := FanoutManifest{
		CmdTemplate:    fmt.Sprintf("'%s' {shard_id} {output_file}", script),
		Workspace:      ws,
		RequiredFields: []string{"id", "score"},
		Concurrency:    4,
		MaxRetries:     1,
		Shards: []ShardSpec{
			{ShardID: "s1", InputFile: "input.txt", OutputFile: "out/s1.json"},
			{ShardID: "s2", InputFile: "input.txt", OutputFile: "out/s2.json"},
			{ShardID: "s3", InputFile: "input.txt", OutputFile: "out/s3.json"},
			{ShardID: "s4", InputFile: "input.txt", OutputFile: "out/s4.json"},
		},
	}

	res, err := RunFanout(context.Background(), manifest, fanoutOptions{
		OutDir: filepath.Join(dir, "logs"),
	})
	if err != nil {
		t.Fatalf("RunFanout error: %v", err)
	}
	if res.CompletenessOK {
		t.Fatalf("expected completeness_ok=false with invalid s3 and missing s4")
	}
	if res.Passed != 2 || res.Failed != 2 {
		t.Fatalf("expected 2 passed, 2 failed, got %+v", res)
	}
	if res.Shards[1].Attempts != 2 || res.Shards[1].Status != "PASS" {
		t.Fatalf("expected s2 to recover on retry 2, got %+v", res.Shards[1])
	}
	if len(res.MissingShards) != 2 || res.MissingShards[0] != "s3" || res.MissingShards[1] != "s4" {
		t.Fatalf("expected missing_shards [s3 s4], got %v", res.MissingShards)
	}

	statePath := filepath.Join(dir, "resume_state.json")
	priorState := FanoutState{
		Shards: []ShardResult{
			{ShardID: "s1", Status: "FAIL", OutputFile: filepath.Join(ws, "out/s1.json")},
			{ShardID: "s1", Status: "PASS", OutputFile: filepath.Join(ws, "out/s1.json")},
			{ShardID: "s2", Status: "PASS", OutputFile: filepath.Join(ws, "out/s2.json")},
			{ShardID: "s2", Status: "FAIL", OutputFile: filepath.Join(ws, "out/s2.json")},
		},
	}
	stateBytes, err := json.Marshal(priorState)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(statePath, stateBytes, 0o644); err != nil {
		t.Fatal(err)
	}

	passScript := filepath.Join(dir, "pass.sh")
	if err := os.WriteFile(passScript, []byte("#!/bin/sh\nprintf '{\"id\":\"%s\",\"score\":99}\n' \"$1\" > \"$2\"\n"), 0o755); err != nil {
		t.Fatal(err)
	}
	resumeManifest := FanoutManifest{
		CmdTemplate:    fmt.Sprintf("'%s' {shard_id} {output_file}", passScript),
		Workspace:      ws,
		RequiredFields: []string{"id", "score"},
		Concurrency:    4,
		Shards: []ShardSpec{
			{ShardID: "s1", InputFile: "input.txt", OutputFile: "out/s1.json"},
			{ShardID: "s2", InputFile: "input.txt", OutputFile: "out/s2.json"},
			{ShardID: "s5", InputFile: "input.txt", OutputFile: "out/s5.json"},
		},
	}

	resumed, err := RunFanout(context.Background(), resumeManifest, fanoutOptions{
		ResumePath: statePath,
		OutDir:     filepath.Join(dir, "logs2"),
	})
	if err != nil {
		t.Fatalf("RunFanout resume error: %v", err)
	}
	if !resumed.CompletenessOK || resumed.Cached != 2 || resumed.Passed != 1 || len(resumed.MissingShards) != 0 {
		t.Fatalf("unexpected resumed fanout summary: %+v", resumed)
	}
	s1Runs, err := os.ReadFile(s1Counter)
	if err != nil {
		t.Fatal(err)
	}
	if string(s1Runs) != "x" {
		t.Fatalf("expected s1 to be cached without rerunning, count=%q", string(s1Runs))
	}
}

func TestRealParallelismSpeedup(t *testing.T) {
	dir := t.TempDir()
	const n = 40
	tasks := make([]TaskSpec, n)
	for i := 0; i < n; i++ {
		art := filepath.Join(dir, fmt.Sprintf("art-%02d.txt", i))
		tasks[i] = TaskSpec{
			ID:                fmt.Sprintf("t-%02d", i),
			Cmd:               fmt.Sprintf("sleep 0.030 && printf ok > '%s'", art),
			RequiredArtifacts: []string{art},
		}
	}

	summary, err := RunDAG(context.Background(), DAGSpec{Tasks: tasks}, dagOptions{
		Concurrency: n,
		OutDir:      filepath.Join(dir, "logs"),
	})
	if err != nil {
		t.Fatalf("RunDAG speedup test error: %v", err)
	}
	if !summary.CompletenessOK || summary.Passed != n || summary.Failed != 0 {
		t.Fatalf("expected all %d tasks complete, got %+v", n, summary)
	}
	if summary.SumTaskMS < 1000 {
		t.Fatalf("expected sum_task_ms >= 1000 for 40x30ms, got %d", summary.SumTaskMS)
	}
	if summary.Speedup <= 8.0 {
		t.Fatalf("expected real parallelism speedup > 8.0, got %.2f (wall=%dms sum=%dms)", summary.Speedup, summary.WallMS, summary.SumTaskMS)
	}
}

func TestCLIExitCodesAndBench(t *testing.T) {
	dir := t.TempDir()
	goodSpec := filepath.Join(dir, "good.json")
	badSpec := filepath.Join(dir, "bad.json")
	outGood := filepath.Join(dir, "good.out")

	if err := os.WriteFile(goodSpec, []byte(fmt.Sprintf(`{"tasks":[{"id":"ok","cmd":"printf 1 > '%s'","output_file":"%s"}]}`, outGood, outGood)), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(badSpec, []byte(`{"tasks":[{"id":"bad","cmd":"exit 1"}]}`), 0o644); err != nil {
		t.Fatal(err)
	}

	if code := run([]string{"dag", goodSpec, "--out-dir", filepath.Join(dir, "logs-good")}); code != 0 {
		t.Fatalf("expected exit 0 for passing dag, got %d", code)
	}
	if code := run([]string{"dag", badSpec, "--out-dir", filepath.Join(dir, "logs-bad")}); code == 0 {
		t.Fatalf("expected non-zero exit for failing dag")
	}
	if code := run([]string{"bench", "--tasks", "8", "--work-ms", "10", "--concurrency", "8"}); code != 0 {
		t.Fatalf("expected exit 0 for bench, got %d", code)
	}
}

func TestDAGTimeoutKillsSubprocess(t *testing.T) {
	dir := t.TempDir()
	spec := DAGSpec{
		Tasks: []TaskSpec{
			{
				ID:        "slow",
				Cmd:       "sleep 5",
				TimeoutMS: 40,
			},
		},
	}
	summary, err := RunDAG(context.Background(), spec, dagOptions{
		Concurrency: 1,
		OutDir:      filepath.Join(dir, "logs"),
	})
	if err != nil {
		t.Fatalf("RunDAG error: %v", err)
	}
	if summary.CompletenessOK || summary.Failed != 1 {
		t.Fatalf("expected timeout failure, got %+v", summary)
	}
	if !strings.Contains(summary.Tasks[0].Error, "timed out") {
		t.Fatalf("expected timed out error, got %q", summary.Tasks[0].Error)
	}
	if summary.WallMS >= 1000 {
		t.Fatalf("expected timeout to kill subprocess quickly, wall_ms=%d", summary.WallMS)
	}
}

func captureStdoutRun(t *testing.T, args []string, stdinData string) (int, string) {
	t.Helper()
	origStdout := os.Stdout
	r, w, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	os.Stdout = w
	if stdinData != "" {
		origStdin := stdinOverride
		stdinOverride = strings.NewReader(stdinData)
		defer func() {
			stdinOverride = origStdin
		}()
	}

	var buf bytes.Buffer
	done := make(chan error, 1)
	go func() {
		_, copyErr := io.Copy(&buf, r)
		done <- copyErr
	}()

	code := run(args)
	_ = w.Close()
	os.Stdout = origStdout
	if copyErr := <-done; copyErr != nil {
		t.Fatal(copyErr)
	}
	_ = r.Close()
	return code, buf.String()
}

func runTestCmd(t *testing.T, dir, bin string, args ...string) string {
	t.Helper()
	cmd := exec.Command(bin, args...)
	cmd.Dir = dir
	out, err := cmd.CombinedOutput()
	if err != nil {
		t.Fatalf("%s %s in %s failed: %v\n%s", bin, strings.Join(args, " "), dir, err, string(out))
	}
	return string(out)
}

func TestDAGAndFanoutStdinAndInlineSpec(t *testing.T) {
	dir := t.TempDir()

	dagSpec1 := fmt.Sprintf(`{"tasks":[{"id":"t1","cmd":"printf spec_ok > '%s/spec.out'","output_file":"%s/spec.out"}]}`, dir, dir)
	code, out := captureStdoutRun(t, []string{"dag", "--spec", dagSpec1, "--out-dir", filepath.Join(dir, "dag-spec-logs")}, "")
	if code != 0 {
		t.Fatalf("dag --spec failed code=%d out=%s", code, out)
	}
	var dagRes DAGSummary
	if err := json.Unmarshal([]byte(out), &dagRes); err != nil {
		t.Fatalf("parse dag --spec output: %v (%s)", err, out)
	}
	if !dagRes.CompletenessOK || dagRes.Passed != 1 {
		t.Fatalf("unexpected dag --spec summary: %+v", dagRes)
	}

	dagSpec2 := fmt.Sprintf(`{"tasks":[{"id":"t2","cmd":"printf stdin_ok > '%s/stdin.out'","output_file":"%s/stdin.out"}]}`, dir, dir)
	code, out = captureStdoutRun(t, []string{"dag", "-", "--out-dir", filepath.Join(dir, "dag-stdin-logs")}, dagSpec2)
	if code != 0 {
		t.Fatalf("dag - failed code=%d out=%s", code, out)
	}
	if err := json.Unmarshal([]byte(out), &dagRes); err != nil {
		t.Fatalf("parse dag - output: %v", err)
	}
	if !dagRes.CompletenessOK || dagRes.Passed != 1 {
		t.Fatalf("unexpected dag - summary: %+v", dagRes)
	}

	dummySpec := filepath.Join(dir, "dummy.json")
	if err := os.WriteFile(dummySpec, []byte(dagSpec1), 0o644); err != nil {
		t.Fatal(err)
	}
	if code := run([]string{"dag", dummySpec, "--spec", dagSpec1}); code == 0 {
		t.Fatalf("expected error combining positional spec and --spec")
	}

	ws := filepath.Join(dir, "ws")
	if err := os.MkdirAll(ws, 0o755); err != nil {
		t.Fatal(err)
	}
	fanoutInline := fmt.Sprintf(`{"cmd_template":"printf '{\"id\":\"{shard_id}\"}' > {output_file}","workspace":"%s","required_fields":["id"],"shards":[{"shard_id":"s1","output_file":"out1.json"}]}`, ws)
	code, out = captureStdoutRun(t, []string{"fanout", "--spec", fanoutInline, "--out-dir", filepath.Join(dir, "fan-spec-logs")}, "")
	if code != 0 {
		t.Fatalf("fanout --spec failed code=%d out=%s", code, out)
	}
	var fanRes FanoutSummary
	if err := json.Unmarshal([]byte(out), &fanRes); err != nil {
		t.Fatalf("parse fanout --spec output: %v", err)
	}
	if !fanRes.CompletenessOK || fanRes.Passed != 1 {
		t.Fatalf("unexpected fanout --spec summary: %+v", fanRes)
	}

	fanoutStdin := fmt.Sprintf(`{"cmd_template":"printf '{\"id\":\"{shard_id}\"}' > {output_file}","workspace":"%s","required_fields":["id"],"shards":[{"shard_id":"s2","output_file":"out2.json"}]}`, ws)
	code, out = captureStdoutRun(t, []string{"fanout", "-", "--out-dir", filepath.Join(dir, "fan-stdin-logs")}, fanoutStdin)
	if code != 0 {
		t.Fatalf("fanout - failed code=%d out=%s", code, out)
	}
	if err := json.Unmarshal([]byte(out), &fanRes); err != nil {
		t.Fatalf("parse fanout - output: %v", err)
	}
	if !fanRes.CompletenessOK || fanRes.Passed != 1 {
		t.Fatalf("unexpected fanout - summary: %+v", fanRes)
	}
}

func TestCmdParallelNamedTruncationTimeoutAndExit(t *testing.T) {
	dir := t.TempDir()

	parallelItems := make([]CmdItem, 20)
	for i := range parallelItems {
		parallelItems[i] = CmdItem{
			ID:      fmt.Sprintf("p%02d", i),
			Command: "sleep 0.03 && printf ok",
		}
	}
	pSum, err := RunCmdParallel(context.Background(), parallelItems, cmdParallelOptions{
		Concurrency:    20,
		MaxOutputBytes: 2048,
		OutDir:         filepath.Join(dir, "parallel-logs"),
	})
	if err != nil {
		t.Fatalf("RunCmdParallel error: %v", err)
	}
	if !pSum.CompletenessOK || pSum.Passed != 20 || pSum.Failed != 0 {
		t.Fatalf("unexpected parallel summary: %+v", pSum)
	}
	if pSum.Speedup <= 4.0 {
		t.Fatalf("expected speedup > 4.0, got %.2f (wall=%dms sum=%dms)", pSum.Speedup, pSum.WallMS, pSum.SumTaskMS)
	}

	code, out := captureStdoutRun(t, []string{
		"cmd", "--named", "--out-dir", filepath.Join(dir, "named-logs"),
		"alpha=printf hi",
		"beta=X=42 sh -c 'printf %s $X'",
	}, "")
	if code != 0 {
		t.Fatalf("named cmd failed code=%d out=%s", code, out)
	}
	var namedSum CmdSummary
	if err := json.Unmarshal([]byte(out), &namedSum); err != nil {
		t.Fatalf("parse named cmd output: %v", err)
	}
	if namedSum.Total != 2 || namedSum.Passed != 2 {
		t.Fatalf("unexpected named summary: %+v", namedSum)
	}
	if namedSum.Results[0].ID != "alpha" || namedSum.Results[0].Preview != "hi" {
		t.Fatalf("unexpected alpha result: %+v", namedSum.Results[0])
	}
	if namedSum.Results[1].ID != "beta" || namedSum.Results[1].Preview != "42" {
		t.Fatalf("unexpected beta result: %+v", namedSum.Results[1])
	}

	if badCode := run([]string{"cmd", "--named", "=echo"}); badCode == 0 {
		t.Fatalf("expected error for empty named id")
	}
	if badCode := run([]string{"cmd", "--named", "id="}); badCode == 0 {
		t.Fatalf("expected error for empty named command")
	}

	code, out = captureStdoutRun(t, []string{
		"cmd", "--max-output-bytes", "80", "--out-dir", filepath.Join(dir, "trunc-logs"),
		"python3 -c 'print(\"A\"*250 + \"B\"*250)' 2>/dev/null || printf '%0500d' 0 | tr 0 A",
		"printf small",
	}, "")
	if code != 0 {
		t.Fatalf("trunc cmd failed code=%d out=%s", code, out)
	}
	var truncSum CmdSummary
	if err := json.Unmarshal([]byte(out), &truncSum); err != nil {
		t.Fatalf("parse trunc output: %v", err)
	}
	if !truncSum.Results[0].Truncated || !strings.Contains(truncSum.Results[0].Preview, "...[truncated ") {
		t.Fatalf("expected truncated preview on c1, got %+v", truncSum.Results[0])
	}
	if truncSum.Results[0].ID != "c1" || truncSum.Results[1].ID != "c2" {
		t.Fatalf("expected default ids c1/c2, got %s/%s", truncSum.Results[0].ID, truncSum.Results[1].ID)
	}
	if truncSum.Results[1].Truncated || truncSum.Results[1].Preview != "small" {
		t.Fatalf("expected untruncated small preview on c2, got %+v", truncSum.Results[1])
	}
	fullLog, err := os.ReadFile(truncSum.Results[0].LogFile)
	if err != nil || len(strings.TrimSpace(string(fullLog))) != 500 {
		t.Fatalf("expected full 500-byte log file, got len=%d err=%v", len(strings.TrimSpace(string(fullLog))), err)
	}

	code, out = captureStdoutRun(t, []string{
		"cmd", "--timeout-ms", "50", "--out-dir", filepath.Join(dir, "fail-logs"),
		"exit 7",
		"sleep 5",
		"printf ok",
	}, "")
	if code == 0 {
		t.Fatalf("expected non-zero exit when cmd fails")
	}
	var failSum CmdSummary
	if err := json.Unmarshal([]byte(out), &failSum); err != nil {
		t.Fatalf("parse fail cmd output: %v", err)
	}
	if failSum.CompletenessOK || failSum.Passed != 1 || failSum.Failed != 2 {
		t.Fatalf("unexpected fail summary: %+v", failSum)
	}
	if failSum.Results[0].ExitCode != 7 || failSum.Results[0].Status != "FAIL" {
		t.Fatalf("expected exit_code 7 on c1, got %+v", failSum.Results[0])
	}
	if !strings.Contains(failSum.Results[1].Error, "timed out") {
		t.Fatalf("expected timeout error on c2, got %+v", failSum.Results[1])
	}
	if failSum.WallMS >= 1000 {
		t.Fatalf("expected fast timeout kill, wall_ms=%d", failSum.WallMS)
	}
}

func TestReconMarkersFilesOutlineAndMaxBytes(t *testing.T) {
	dir := t.TempDir()
	for _, marker := range []string{"go.mod", "AGENTS.md", "flake.nix"} {
		if err := os.WriteFile(filepath.Join(dir, marker), []byte("marker\n"), 0o644); err != nil {
			t.Fatal(err)
		}
	}

	smallLines := make([]string, 10)
	for i := range smallLines {
		smallLines[i] = fmt.Sprintf("var x%d = %d", i, i)
	}
	if err := os.WriteFile(filepath.Join(dir, "small.go"), []byte(strings.Join(smallLines, "\n")+"\n"), 0o644); err != nil {
		t.Fatal(err)
	}

	bigGo := make([]string, 95)
	bigGo[0] = "package demo"
	bigGo[1] = "type Server struct {"
	bigGo[2] = "}"
	bigGo[3] = "func (s *Server) Start() {"
	for i := 4; i < 94; i++ {
		bigGo[i] = "\t_ = 1"
	}
	bigGo[94] = "}"
	if err := os.WriteFile(filepath.Join(dir, "big.go"), []byte(strings.Join(bigGo, "\n")+"\n"), 0o644); err != nil {
		t.Fatal(err)
	}

	bigNix := make([]string, 90)
	bigNix[0] = "{"
	bigNix[1] = "  unit-swarm-run = true;"
	for i := 2; i < 89; i++ {
		bigNix[i] = "    nested = 1;"
	}
	bigNix[89] = "}"
	if err := os.WriteFile(filepath.Join(dir, "module.nix"), []byte(strings.Join(bigNix, "\n")+"\n"), 0o644); err != nil {
		t.Fatal(err)
	}

	bigMD := make([]string, 90)
	bigMD[0] = "## Architecture"
	for i := 1; i < 90; i++ {
		bigMD[i] = "text line"
	}
	if err := os.WriteFile(filepath.Join(dir, "notes.md"), []byte(strings.Join(bigMD, "\n")+"\n"), 0o644); err != nil {
		t.Fatal(err)
	}

	code, out := captureStdoutRun(t, []string{
		"recon", dir, "--files", "small.go,big.go,module.nix,notes.md,missing.ts",
	}, "")
	if code != 0 {
		t.Fatalf("recon failed code=%d out=%s", code, out)
	}
	var report ReconReport
	if err := json.Unmarshal([]byte(out), &report); err != nil {
		t.Fatalf("parse recon output: %v (%s)", err, out)
	}
	if report.VCS != "none" {
		t.Fatalf("expected vcs=none, got %q", report.VCS)
	}
	for _, m := range []string{"flake.nix", "go.mod", "AGENTS.md"} {
		if !slices.Contains(report.Markers, m) {
			t.Fatalf("expected marker %q in %v", m, report.Markers)
		}
	}
	if len(report.Files) != 5 {
		t.Fatalf("expected 5 file entries, got %d", len(report.Files))
	}
	if !report.Files[0].Exists || report.Files[0].Lines != 10 || report.Files[0].Outline != "" || report.Files[0].Language != "go" {
		t.Fatalf("unexpected small.go entry: %+v", report.Files[0])
	}
	if !report.Files[1].Exists || report.Files[1].Lines != 95 || !strings.Contains(report.Files[1].Outline, "L2: type Server struct") || !strings.Contains(report.Files[1].Outline, "L4: func (s *Server) Start()") {
		t.Fatalf("unexpected big.go entry: %+v", report.Files[1])
	}
	if !report.Files[2].Exists || report.Files[2].Language != "nix" || !strings.Contains(report.Files[2].Outline, "L2: unit-swarm-run = true;") {
		t.Fatalf("unexpected module.nix entry: %+v", report.Files[2])
	}
	if !report.Files[3].Exists || report.Files[3].Language != "markdown" || !strings.Contains(report.Files[3].Outline, "L1: ## Architecture") {
		t.Fatalf("unexpected notes.md entry: %+v", report.Files[3])
	}
	if report.Files[4].Exists || report.Files[4].Language != "typescript" {
		t.Fatalf("unexpected missing.ts entry: %+v", report.Files[4])
	}

	manyGo := make([]string, 220)
	for i := 0; i < 220; i++ {
		if i%2 == 0 {
			manyGo[i] = fmt.Sprintf("func exportedHandlerNameNumber%04d() {}", i)
		} else {
			manyGo[i] = "}"
		}
	}
	if err := os.WriteFile(filepath.Join(dir, "huge.go"), []byte(strings.Join(manyGo, "\n")+"\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	code, boundedOut := captureStdoutRun(t, []string{
		"recon", dir, "--files", "huge.go,big.go", "--max-bytes", "650",
	}, "")
	if code != 0 {
		t.Fatalf("bounded recon failed code=%d", code)
	}
	if len(boundedOut) > 650 {
		t.Fatalf("expected bounded recon <= 650 bytes, got %d: %s", len(boundedOut), boundedOut)
	}
	var boundedReport ReconReport
	if err := json.Unmarshal([]byte(boundedOut), &boundedReport); err != nil {
		t.Fatalf("bounded recon output invalid JSON: %v (%s)", err, boundedOut)
	}

	if missingCode := run([]string{"recon", filepath.Join(dir, "no-such-dir")}); missingCode == 0 {
		t.Fatalf("expected non-zero exit for nonexistent recon dir")
	}

	if _, err := exec.LookPath("git"); err == nil {
		gitDir := filepath.Join(dir, "gitrepo")
		if err := os.MkdirAll(gitDir, 0o755); err != nil {
			t.Fatal(err)
		}
		runTestCmd(t, gitDir, "git", "init")
		if err := os.WriteFile(filepath.Join(gitDir, "hello.txt"), []byte("hi\n"), 0o644); err != nil {
			t.Fatal(err)
		}
		code, gitOut := captureStdoutRun(t, []string{"recon", gitDir}, "")
		if code != 0 {
			t.Fatalf("git recon failed code=%d", code)
		}
		var gitReport ReconReport
		if err := json.Unmarshal([]byte(gitOut), &gitReport); err != nil {
			t.Fatal(err)
		}
		if gitReport.VCS != "git" || !strings.Contains(gitReport.Status, "hello.txt") {
			t.Fatalf("unexpected git recon report: %+v", gitReport)
		}
	}
}

func TestGateGlobMatcherAndParsers(t *testing.T) {
	cases := []struct {
		pattern string
		file    string
		want    bool
	}{
		{"tools/swarm-run/**", "tools/swarm-run/main.go", true},
		{"tools/swarm-run/**", "tools/swarm-run/sub/deep.go", true},
		{"tools/swarm-run/**", "tools/swarm-run-extra/main.go", false},
		{"**/*.go", "main.go", true},
		{"**/*.go", "tools/swarm-run/main.go", true},
		{"**/*.go", "tools/swarm-run/go.mod", false},
		{"tools/*.go", "tools/a.go", true},
		{"tools/*.go", "tools/sub/a.go", false},
		{"exact.nix", "./exact.nix", true},
	}
	for _, tc := range cases {
		if got := matchOwnedGlob(tc.pattern, tc.file); got != tc.want {
			t.Fatalf("matchOwnedGlob(%q, %q) = %v, want %v", tc.pattern, tc.file, got, tc.want)
		}
	}

	porcelain := " M modified.go\n?? sub/new.go\nA  staged.go\nR  old.go -> new.go\n?? \"quoted name.go\"\n"
	parsed := sortedUniquePaths(parseGitStatusPaths(porcelain))
	wantPaths := []string{"modified.go", "new.go", "old.go", "quoted name.go", "staged.go", "sub/new.go"}
	if !slices.Equal(parsed, wantPaths) {
		t.Fatalf("parseGitStatusPaths got %v, want %v", parsed, wantPaths)
	}
}

func TestGateGitSlicesPassOverlapOutOfScopeAndMissing(t *testing.T) {
	if _, err := exec.LookPath("git"); err != nil {
		t.Skip("git not on PATH")
	}

	dir := t.TempDir()
	origin := filepath.Join(dir, "origin")
	if err := os.MkdirAll(origin, 0o755); err != nil {
		t.Fatal(err)
	}
	runTestCmd(t, origin, "git", "init")
	runTestCmd(t, origin, "git", "config", "user.email", "test@example.com")
	runTestCmd(t, origin, "git", "config", "user.name", "Test")
	if err := os.WriteFile(filepath.Join(origin, "README.md"), []byte("base\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	runTestCmd(t, origin, "git", "add", "README.md")
	runTestCmd(t, origin, "git", "commit", "-m", "base")

	ws1 := filepath.Join(dir, "ws1")
	ws2 := filepath.Join(dir, "ws2")
	runTestCmd(t, dir, "git", "clone", origin, ws1)
	runTestCmd(t, dir, "git", "clone", origin, ws2)

	if err := os.MkdirAll(filepath.Join(ws1, "pkg", "a"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(ws1, "pkg", "a", "a.go"), []byte("package a\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.MkdirAll(filepath.Join(ws2, "pkg", "b"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(ws2, "pkg", "b", "b.go"), []byte("package b\n"), 0o644); err != nil {
		t.Fatal(err)
	}

	cleanSpec := fmt.Sprintf(`{
		"repo": "%s",
		"base_rev": "HEAD",
		"slices": [
			{"id": "s1", "workspace": "%s", "owned_globs": ["pkg/a/**"], "required_files": ["pkg/a/a.go"], "verify_cmd": "test -s pkg/a/a.go"},
			{"id": "s2", "workspace": "%s", "owned_globs": ["pkg/b/**"], "required_files": ["pkg/b/b.go"]}
		]
	}`, origin, ws1, ws2)

	code, out := captureStdoutRun(t, []string{"gate", "--spec", cleanSpec, "--out-dir", filepath.Join(dir, "gate-clean")}, "")
	if code != 0 {
		t.Fatalf("expected clean gate pass, got code=%d out=%s", code, out)
	}
	var sum GateSummary
	if err := json.Unmarshal([]byte(out), &sum); err != nil {
		t.Fatal(err)
	}
	if !sum.CompletenessOK || !sum.DisjointOK || sum.Passed != 2 || sum.Failed != 0 || len(sum.Overlaps) != 0 {
		t.Fatalf("unexpected clean gate summary: %+v", sum)
	}

	if err := os.WriteFile(filepath.Join(ws1, "shared.txt"), []byte("1\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(ws2, "shared.txt"), []byte("2\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	overlapSpec := fmt.Sprintf(`{
		"repo": "%s",
		"base_rev": "HEAD",
		"slices": [
			{"id": "s1", "workspace": "%s", "owned_globs": ["pkg/a/**", "shared.txt"], "required_files": ["pkg/a/a.go"]},
			{"id": "s2", "workspace": "%s", "owned_globs": ["pkg/b/**", "shared.txt"], "required_files": ["pkg/b/b.go"]}
		]
	}`, origin, ws1, ws2)
	code, out = captureStdoutRun(t, []string{"gate", "-", "--out-dir", filepath.Join(dir, "gate-overlap")}, overlapSpec)
	if code == 0 {
		t.Fatalf("expected non-zero exit on overlap")
	}
	if err := json.Unmarshal([]byte(out), &sum); err != nil {
		t.Fatal(err)
	}
	if sum.DisjointOK || !slices.Equal(sum.Overlaps, []string{"shared.txt"}) {
		t.Fatalf("expected overlap on shared.txt, got %+v", sum)
	}

	if err := os.Remove(filepath.Join(ws2, "shared.txt")); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(ws1, "empty.txt"), []byte{}, 0o644); err != nil {
		t.Fatal(err)
	}
	badSpec := fmt.Sprintf(`{
		"repo": "%s",
		"base_rev": "HEAD",
		"slices": [
			{"id": "s1", "workspace": "%s", "owned_globs": ["pkg/a/**"], "required_files": ["pkg/a/missing.go", "empty.txt"], "verify_cmd": "exit 1"},
			{"id": "s2", "workspace": "%s", "owned_globs": ["pkg/b/**"], "required_files": ["pkg/b/b.go"]}
		]
	}`, origin, ws1, ws2)
	code, out = captureStdoutRun(t, []string{"gate", "--spec", badSpec, "--out-dir", filepath.Join(dir, "gate-bad")}, "")
	if code == 0 {
		t.Fatalf("expected non-zero exit on out-of-scope + missing + verify fail")
	}
	if err := json.Unmarshal([]byte(out), &sum); err != nil {
		t.Fatal(err)
	}
	if sum.CompletenessOK || sum.Failed != 1 || sum.Passed != 1 {
		t.Fatalf("unexpected bad gate summary: %+v", sum)
	}
	s1 := sum.Slices[0]
	if s1.VerifyOK || !slices.Contains(s1.OutOfScopeFiles, "shared.txt") || !slices.Contains(s1.MissingFiles, "pkg/a/missing.go") || !slices.Contains(s1.MissingFiles, "empty.txt") {
		t.Fatalf("unexpected s1 failure details: %+v", s1)
	}
}

func TestGateJJSlicesAndRecon(t *testing.T) {
	if _, err := exec.LookPath("jj"); err != nil {
		t.Skip("jj not on PATH")
	}
	if _, err := exec.LookPath("git"); err != nil {
		t.Skip("git not on PATH")
	}

	dir := t.TempDir()
	base := filepath.Join(dir, "base")
	runTestCmd(t, dir, "jj", "git", "init", base)
	runTestCmd(t, base, "jj", "config", "set", "--repo", "user.name", "Test")
	runTestCmd(t, base, "jj", "config", "set", "--repo", "user.email", "test@example.com")
	if err := os.WriteFile(filepath.Join(base, "root.txt"), []byte("root\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	runTestCmd(t, base, "jj", "commit", "-m", "init")

	w1 := filepath.Join(dir, "w1")
	w2 := filepath.Join(dir, "w2")
	runTestCmd(t, base, "jj", "workspace", "add", "--name", "w1", w1)
	runTestCmd(t, base, "jj", "workspace", "add", "--name", "w2", w2)

	if err := os.MkdirAll(filepath.Join(w1, "dir1"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(w1, "dir1", "a.go"), []byte("package dir1\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.MkdirAll(filepath.Join(w2, "dir2"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(w2, "dir2", "b.go"), []byte("package dir2\n"), 0o644); err != nil {
		t.Fatal(err)
	}

	code, reconOut := captureStdoutRun(t, []string{"recon", w1}, "")
	if code != 0 {
		t.Fatalf("jj recon failed code=%d", code)
	}
	var reconRep ReconReport
	if err := json.Unmarshal([]byte(reconOut), &reconRep); err != nil {
		t.Fatal(err)
	}
	if reconRep.VCS != "jj" || !strings.Contains(reconRep.Status, "dir1/a.go") || !strings.Contains(reconRep.Workspaces, "w1") {
		t.Fatalf("unexpected jj recon report: %+v", reconRep)
	}

	gateSpec := fmt.Sprintf(`{
		"repo": "%s",
		"base_rev": "@-",
		"slices": [
			{"id": "w1", "workspace": "%s", "owned_globs": ["dir1/**"], "required_files": ["dir1/a.go"]},
			{"id": "w2", "workspace": "%s", "owned_globs": ["dir2/**"], "required_files": ["dir2/b.go"]}
		]
	}`, base, w1, w2)
	code, gateOut := captureStdoutRun(t, []string{"gate", "--spec", gateSpec, "--out-dir", filepath.Join(dir, "jj-gate-logs")}, "")
	if code != 0 {
		t.Fatalf("expected jj gate pass, got code=%d out=%s", code, gateOut)
	}
	var sum GateSummary
	if err := json.Unmarshal([]byte(gateOut), &sum); err != nil {
		t.Fatal(err)
	}
	if !sum.CompletenessOK || !sum.DisjointOK || sum.Passed != 2 || !slices.Equal(sum.Slices[0].ChangedFiles, []string{"dir1/a.go"}) {
		t.Fatalf("unexpected jj gate summary: %+v", sum)
	}
}

func TestSpansMultiRangeOutlineAndGrep(t *testing.T) {
	dir := t.TempDir()
	shortPath := filepath.Join(dir, "short.go")
	shortContent := "package demo\n\nfunc Alpha() int {\n\treturn 1\n}\n\nfunc Beta() int {\n\treturn 2\n}\n"
	if err := os.WriteFile(shortPath, []byte(shortContent), 0o644); err != nil {
		t.Fatal(err)
	}

	var longBuilder strings.Builder
	longBuilder.WriteString("package big\n")
	for i := 1; i <= 350; i++ {
		if i == 50 || i == 250 {
			longBuilder.WriteString(fmt.Sprintf("func TargetFunc%d() {}\n", i))
		} else {
			longBuilder.WriteString(fmt.Sprintf("var v%d = %d\n", i, i))
		}
	}
	longPath := filepath.Join(dir, "long.go")
	if err := os.WriteFile(longPath, []byte(longBuilder.String()), 0o644); err != nil {
		t.Fatal(err)
	}

	code, out := captureStdoutRun(t, []string{
		"spans", "--dir", dir,
		"short.go:3:5", "short.go:4:8",
		"long.go",
	}, "")
	if code != 0 {
		t.Fatalf("spans failed code=%d out=%s", code, out)
	}
	var rep SpansReport
	if err := json.Unmarshal([]byte(out), &rep); err != nil {
		t.Fatal(err)
	}
	if rep.TotalFiles != 2 {
		t.Fatalf("expected 2 files, got %+v", rep)
	}
	if rep.Items[0].Mode != "spans" || len(rep.Items[0].Blocks) != 1 || rep.Items[0].Blocks[0].StartLine != 3 || rep.Items[0].Blocks[0].EndLine != 8 {
		t.Fatalf("expected merged span 3..8, got %+v", rep.Items[0])
	}
	if rep.Items[1].Mode != "outline" || !strings.Contains(rep.Items[1].Outline, "TargetFunc50") {
		t.Fatalf("expected auto-outline on >300 line file, got %+v", rep.Items[1])
	}

	codeG, outG := captureStdoutRun(t, []string{
		"spans", "--dir", dir, "--grep", "TargetFunc[0-9]+", "--context", "1",
	}, "")
	if codeG != 0 {
		t.Fatalf("spans grep failed code=%d out=%s", codeG, outG)
	}
	var grepRep SpansReport
	if err := json.Unmarshal([]byte(outG), &grepRep); err != nil {
		t.Fatal(err)
	}
	if grepRep.TotalMatches != 2 || len(grepRep.Items) != 1 || len(grepRep.Items[0].Blocks) != 2 {
		t.Fatalf("expected 2 grep blocks, got %+v", grepRep)
	}
}

func TestVerifyPlanAndParallelExecution(t *testing.T) {
	dir := t.TempDir()
	pkgJSON := `{
		"name": "demo-proj",
		"scripts": {
			"typecheck": "echo typecheck-ok",
			"lint": "echo src/bad.ts:14:3: error TS2322: bad assign && exit 1",
			"lint:boundaries": "echo boundaries-ok",
			"format:check": "echo fmt-ok"
		}
	}`
	if err := os.WriteFile(filepath.Join(dir, "package.json"), []byte(pkgJSON), 0o644); err != nil {
		t.Fatal(err)
	}

	codePlan, planOut := captureStdoutRun(t, []string{"verify", dir, "--plan"}, "")
	if codePlan != 0 {
		t.Fatalf("verify --plan failed code=%d out=%s", codePlan, planOut)
	}
	var planRep VerifyReport
	if err := json.Unmarshal([]byte(planOut), &planRep); err != nil {
		t.Fatal(err)
	}
	if !planRep.PlannedOnly || planRep.Total != 4 {
		t.Fatalf("expected 4 planned checks, got %+v", planRep)
	}

	fakeBin := filepath.Join(dir, "bin")
	if err := os.MkdirAll(fakeBin, 0o755); err != nil {
		t.Fatal(err)
	}
	fakeBun := "#!/bin/sh\nif [ \"$2\" = \"lint\" ]; then\n  echo 'src/bad.ts:14:3: error TS2322: bad assign'\n  exit 1\nfi\necho ok\n"
	if err := os.WriteFile(filepath.Join(fakeBin, "bun"), []byte(fakeBun), 0o755); err != nil {
		t.Fatal(err)
	}
	t.Setenv("PATH", fakeBin+string(os.PathListSeparator)+os.Getenv("PATH"))

	codeRun, runOut := captureStdoutRun(t, []string{"verify", dir, "--out-dir", filepath.Join(dir, "vlogs")}, "")
	if codeRun == 0 {
		t.Fatalf("expected failing verify exit code, got 0: %s", runOut)
	}
	var runRep VerifyReport
	if err := json.Unmarshal([]byte(runOut), &runRep); err != nil {
		t.Fatal(err)
	}
	if runRep.Passed != 3 || runRep.Failed != 1 {
		t.Fatalf("expected 3 passed and 1 failed, got %+v", runRep)
	}
	foundErr := false
	for _, chk := range runRep.Checks {
		if chk.ID == "lint" && len(chk.FirstErrors) > 0 && strings.Contains(chk.FirstErrors[0], "src/bad.ts:14:3") {
			foundErr = true
		}
	}
	if !foundErr {
		t.Fatalf("expected first_errors extraction for lint, got %+v", runRep.Checks)
	}
}
