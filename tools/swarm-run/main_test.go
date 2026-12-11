package main

import (
	"context"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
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
