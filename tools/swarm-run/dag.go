package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

type TaskSpec struct {
	ID                string            `json:"id"`
	Deps              []string          `json:"deps"`
	Cmd               string            `json:"cmd"`
	Cwd               string            `json:"cwd"`
	Env               map[string]string `json:"env"`
	TimeoutMS         int               `json:"timeout_ms"`
	Retries           int               `json:"retries"`
	VerifyCmd         string            `json:"verify_cmd"`
	OutputFile        string            `json:"output_file"`
	RequiredArtifacts []string          `json:"required_artifacts"`
}

type DAGSpec struct {
	Tasks []TaskSpec `json:"tasks"`
}

type TaskResult struct {
	ID         string `json:"id"`
	Status     string `json:"status"`
	Attempts   int    `json:"attempts"`
	DurationMS int64  `json:"duration_ms"`
	LogFile    string `json:"log_file"`
	Error      string `json:"error"`
}

type DAGState struct {
	Tasks []TaskResult `json:"tasks"`
}

type DAGSummary struct {
	Total            int          `json:"total"`
	Passed           int          `json:"passed"`
	Cached           int          `json:"cached"`
	Failed           int          `json:"failed"`
	Retried          int          `json:"retried"`
	CompletenessOK   bool         `json:"completeness_ok"`
	MissingArtifacts []string     `json:"missing_artifacts"`
	WallMS           int64        `json:"wall_ms"`
	SumTaskMS        int64        `json:"sum_task_ms"`
	Speedup          float64      `json:"speedup"`
	StateFile        string       `json:"state_file"`
	Tasks            []TaskResult `json:"tasks"`
}

type BenchSummary struct {
	Tasks          int     `json:"tasks"`
	Concurrency    int     `json:"concurrency"`
	WallMS         int64   `json:"wall_ms"`
	SumTaskMS      int64   `json:"sum_task_ms"`
	Speedup        float64 `json:"speedup"`
	CompletenessOK bool    `json:"completeness_ok"`
}

type dagOptions struct {
	Concurrency int
	ResumePath  string
	OutDir      string
}

func cmdDAG(args []string) (bool, error) {
	var concStr, resumePath, outDir, specJSON string
	pos, seen, err := parseArgs(args, map[string]*string{
		"--concurrency": &concStr,
		"--resume":      &resumePath,
		"--out-dir":     &outDir,
		"--spec":        &specJSON,
	})
	if err != nil {
		return false, err
	}
	raw, source, err := readSpecBytes(pos, specJSON, seen["--spec"], "dag", "spec.json")
	if err != nil {
		return false, err
	}
	concurrency := defaultConcurrency()
	if seen["--concurrency"] {
		concurrency, err = parsePositiveInt(concStr, "--concurrency")
		if err != nil {
			return false, err
		}
	}
	spec, err := parseDAGSpecBytes(raw, source)
	if err != nil {
		return false, err
	}
	summary, err := RunDAG(context.Background(), spec, dagOptions{
		Concurrency: concurrency,
		ResumePath:  resumePath,
		OutDir:      outDir,
	})
	if err != nil {
		return false, err
	}
	if err := emitCompactJSON(summary); err != nil {
		return false, err
	}
	return !summary.CompletenessOK || summary.Failed != 0, nil
}

func cmdBench(args []string) (bool, error) {
	var tasksStr, workStr, concStr string
	pos, seen, err := parseArgs(args, map[string]*string{
		"--tasks":       &tasksStr,
		"--work-ms":     &workStr,
		"--concurrency": &concStr,
	})
	if err != nil {
		return false, err
	}
	if len(pos) != 0 {
		return false, fmt.Errorf("bench takes no positional arguments")
	}
	numTasks := 100
	workMS := 50
	concurrency := 100
	if seen["--tasks"] {
		numTasks, err = parsePositiveInt(tasksStr, "--tasks")
		if err != nil {
			return false, err
		}
	}
	if seen["--work-ms"] {
		workMS, err = parseNonNegInt(workStr, "--work-ms")
		if err != nil {
			return false, err
		}
	}
	if seen["--concurrency"] {
		concurrency, err = parsePositiveInt(concStr, "--concurrency")
		if err != nil {
			return false, err
		}
	}

	tmpDir, err := os.MkdirTemp("", "swarm-run-bench-*")
	if err != nil {
		return false, err
	}
	defer os.RemoveAll(tmpDir)

	sleepSec := fmt.Sprintf("%.3f", float64(workMS)/1000.0)
	tasks := make([]TaskSpec, numTasks)
	for i := 0; i < numTasks; i++ {
		artPath := filepath.Join(tmpDir, fmt.Sprintf("task-%04d.ok", i))
		cmd := fmt.Sprintf("printf ok > '%s'", artPath)
		if workMS > 0 {
			cmd = fmt.Sprintf("sleep %s && printf ok > '%s'", sleepSec, artPath)
		}
		tasks[i] = TaskSpec{
			ID:                fmt.Sprintf("bench-%04d", i),
			Cmd:               cmd,
			RequiredArtifacts: []string{artPath},
		}
	}

	summary, err := RunDAG(context.Background(), DAGSpec{Tasks: tasks}, dagOptions{
		Concurrency: concurrency,
		OutDir:      filepath.Join(tmpDir, "logs"),
	})
	if err != nil {
		return false, err
	}

	out := BenchSummary{
		Tasks:          numTasks,
		Concurrency:    concurrency,
		WallMS:         summary.WallMS,
		SumTaskMS:      summary.SumTaskMS,
		Speedup:        summary.Speedup,
		CompletenessOK: summary.CompletenessOK && summary.Failed == 0,
	}
	if err := emitCompactJSON(out); err != nil {
		return false, err
	}
	return !out.CompletenessOK, nil
}

func parseDAGSpecBytes(data []byte, source string) (DAGSpec, error) {
	var spec DAGSpec
	if err := json.Unmarshal(data, &spec); err != nil {
		return DAGSpec{}, fmt.Errorf("parse %s: %w", source, err)
	}
	return spec, nil
}

func LoadDAGSpec(path string) (DAGSpec, error) {
	data, source, err := readPathOrStdin(path)
	if err != nil {
		return DAGSpec{}, err
	}
	return parseDAGSpecBytes(data, source)
}

type validatedDAG struct {
	Order      []string
	TaskByID   map[string]TaskSpec
	DepsByID   map[string][]string
	Dependents map[string][]string
	IndexByID  map[string]int
}

func ValidateDAG(spec DAGSpec) (validatedDAG, error) {
	if len(spec.Tasks) == 0 {
		return validatedDAG{}, fmt.Errorf("manifest has no tasks")
	}

	taskByID := make(map[string]TaskSpec, len(spec.Tasks))
	indexByID := make(map[string]int, len(spec.Tasks))
	for i, t := range spec.Tasks {
		if strings.TrimSpace(t.ID) == "" {
			return validatedDAG{}, fmt.Errorf("task at index %d has empty id", i)
		}
		if _, dup := taskByID[t.ID]; dup {
			return validatedDAG{}, fmt.Errorf("duplicate task id %q", t.ID)
		}
		if strings.TrimSpace(t.Cmd) == "" {
			return validatedDAG{}, fmt.Errorf("task %q has empty cmd", t.ID)
		}
		if t.Retries < 0 {
			return validatedDAG{}, fmt.Errorf("task %q has negative retries", t.ID)
		}
		taskByID[t.ID] = t
		indexByID[t.ID] = i
	}

	depsByID := make(map[string][]string, len(spec.Tasks))
	dependents := make(map[string][]string, len(spec.Tasks))
	inDegree := make(map[string]int, len(spec.Tasks))

	for _, t := range spec.Tasks {
		seenDep := make(map[string]struct{}, len(t.Deps))
		uniqueDeps := make([]string, 0, len(t.Deps))
		for _, dep := range t.Deps {
			if _, ok := taskByID[dep]; !ok {
				return validatedDAG{}, fmt.Errorf("task %q depends on unknown task %q", t.ID, dep)
			}
			if dep == t.ID {
				return validatedDAG{}, fmt.Errorf("cycle detected involving task %q", t.ID)
			}
			if _, dup := seenDep[dep]; dup {
				continue
			}
			seenDep[dep] = struct{}{}
			uniqueDeps = append(uniqueDeps, dep)
			dependents[dep] = append(dependents[dep], t.ID)
		}
		depsByID[t.ID] = uniqueDeps
		inDegree[t.ID] = len(uniqueDeps)
	}

	queue := make([]string, 0, len(spec.Tasks))
	for _, t := range spec.Tasks {
		if inDegree[t.ID] == 0 {
			queue = append(queue, t.ID)
		}
	}

	order := make([]string, 0, len(spec.Tasks))
	for len(queue) > 0 {
		curr := queue[0]
		queue = queue[1:]
		order = append(order, curr)
		for _, next := range dependents[curr] {
			inDegree[next]--
			if inDegree[next] == 0 {
				queue = append(queue, next)
			}
		}
	}

	if len(order) != len(spec.Tasks) {
		return validatedDAG{}, fmt.Errorf("dependency cycle detected in DAG (%d of %d tasks sortable)", len(order), len(spec.Tasks))
	}

	return validatedDAG{
		Order:      order,
		TaskByID:   taskByID,
		DepsByID:   depsByID,
		Dependents: dependents,
		IndexByID:  indexByID,
	}, nil
}

func expectedArtifactPaths(t TaskSpec) []string {
	seen := make(map[string]struct{}, len(t.RequiredArtifacts)+1)
	paths := make([]string, 0, len(t.RequiredArtifacts)+1)
	add := func(raw string) {
		if raw == "" {
			return
		}
		resolved := resolvePath(t.Cwd, raw)
		if _, ok := seen[resolved]; ok {
			return
		}
		seen[resolved] = struct{}{}
		paths = append(paths, resolved)
	}
	if t.OutputFile != "" {
		add(t.OutputFile)
	}
	for _, a := range t.RequiredArtifacts {
		add(a)
	}
	return paths
}

func missingTaskArtifacts(t TaskSpec) []string {
	var missing []string
	for _, p := range expectedArtifactPaths(t) {
		info, err := os.Stat(p)
		if err != nil || info.IsDir() || info.Size() == 0 {
			missing = append(missing, p)
		}
	}
	return missing
}

func loadDAGState(path string) (map[string]TaskResult, error) {
	out := make(map[string]TaskResult)
	if path == "" {
		return out, nil
	}
	data, err := os.ReadFile(path)
	if err != nil {
		if errors.Is(err, os.ErrNotExist) {
			return out, nil
		}
		return nil, err
	}
	if len(strings.TrimSpace(string(data))) == 0 {
		return out, nil
	}
	var st DAGState
	if err := json.Unmarshal(data, &st); err != nil {
		return nil, fmt.Errorf("parse state %s: %w", path, err)
	}
	for _, r := range st.Tasks {
		out[r.ID] = r
	}
	return out, nil
}

func RunDAG(ctx context.Context, spec DAGSpec, opts dagOptions) (DAGSummary, error) {
	graph, err := ValidateDAG(spec)
	if err != nil {
		return DAGSummary{}, err
	}

	concurrency := opts.Concurrency
	if concurrency <= 0 {
		concurrency = defaultConcurrency()
	}
	if concurrency > len(spec.Tasks) {
		concurrency = len(spec.Tasks)
	}

	priorState, err := loadDAGState(opts.ResumePath)
	if err != nil {
		return DAGSummary{}, err
	}

	outDir, _, err := prepareOutDir(opts.OutDir)
	if err != nil {
		return DAGSummary{}, err
	}

	stateFile := ""
	if opts.ResumePath != "" {
		stateFile = opts.ResumePath
	} else if opts.OutDir != "" {
		stateFile = filepath.Join(outDir, "state.json")
	}

	results := make([]TaskResult, len(spec.Tasks))
	mustRun := make(map[string]bool, len(spec.Tasks))
	passed := make(map[string]bool, len(spec.Tasks))
	sumNSByID := make(map[string]int64, len(spec.Tasks))

	for _, id := range graph.Order {
		t := graph.TaskByID[id]
		depsCached := true
		for _, dep := range graph.DepsByID[id] {
			if mustRun[dep] {
				depsCached = false
				break
			}
		}
		prior, hasPrior := priorState[id]
		priorOK := hasPrior && (prior.Status == "PASS" || prior.Status == "CACHED")
		if opts.ResumePath != "" && depsCached && priorOK && len(missingTaskArtifacts(t)) == 0 {
			mustRun[id] = false
			passed[id] = true
			results[graph.IndexByID[id]] = TaskResult{
				ID:         id,
				Status:     "CACHED",
				Attempts:   0,
				DurationMS: 0,
				LogFile:    prior.LogFile,
				Error:      "",
			}
		} else {
			mustRun[id] = true
		}
	}

	remInDegree := make(map[string]int, len(spec.Tasks))
	numToRun := 0
	for _, id := range graph.Order {
		if !mustRun[id] {
			continue
		}
		numToRun++
		count := 0
		for _, dep := range graph.DepsByID[id] {
			if mustRun[dep] {
				count++
			}
		}
		remInDegree[id] = count
	}

	wallStart := time.Now()

	if numToRun > 0 {
		readyCh := make(chan string, len(spec.Tasks))
		depFailed := make(map[string]string, len(spec.Tasks))
		var mu sync.Mutex
		remaining := numToRun

		for _, id := range graph.Order {
			if mustRun[id] && remInDegree[id] == 0 {
				readyCh <- id
			}
		}

		var wg sync.WaitGroup
		workers := concurrency
		if workers > numToRun {
			workers = numToRun
		}
		for w := 0; w < workers; w++ {
			wg.Add(1)
			go func() {
				defer wg.Done()
				for id := range readyCh {
					mu.Lock()
					failedDep := depFailed[id]
					mu.Unlock()

					var res TaskResult
					var durNS int64
					var ok bool

					if failedDep != "" {
						res = TaskResult{
							ID:         id,
							Status:     "FAIL",
							Attempts:   0,
							DurationMS: 0,
							LogFile:    "",
							Error:      fmt.Sprintf("blocked by failed dependency %q", failedDep),
						}
					} else {
						res, durNS, ok = executeDAGTask(ctx, graph.TaskByID[id], outDir)
					}

					mu.Lock()
					results[graph.IndexByID[id]] = res
					passed[id] = ok
					sumNSByID[id] = durNS
					remaining--
					for _, child := range graph.Dependents[id] {
						if !mustRun[child] {
							continue
						}
						if !ok && depFailed[child] == "" {
							depFailed[child] = id
						}
						remInDegree[child]--
						if remInDegree[child] == 0 {
							readyCh <- child
						}
					}
					if remaining == 0 {
						close(readyCh)
					}
					mu.Unlock()
				}
			}()
		}
		wg.Wait()
	}

	wallDuration := time.Since(wallStart)
	wallMS := wallDuration.Milliseconds()
	var sumTaskMS int64
	var sumTaskNS int64
	var passedCount, cachedCount, failedCount, retriedCount int
	missingArtifacts := make([]string, 0)
	seenMissing := make(map[string]struct{})
	completenessOK := true

	for i, t := range spec.Tasks {
		res := results[i]
		sumTaskMS += res.DurationMS
		sumTaskNS += sumNSByID[t.ID]
		if res.Attempts > 1 {
			retriedCount++
		}
		switch res.Status {
		case "PASS":
			passedCount++
		case "CACHED":
			cachedCount++
		default:
			failedCount++
			completenessOK = false
		}
		for _, m := range missingTaskArtifacts(t) {
			completenessOK = false
			if _, ok := seenMissing[m]; !ok {
				seenMissing[m] = struct{}{}
				missingArtifacts = append(missingArtifacts, m)
			}
		}
	}

	if stateFile != "" {
		if err := writeJSONAtomic(stateFile, DAGState{Tasks: results}); err != nil {
			return DAGSummary{}, err
		}
	}

	return DAGSummary{
		Total:            len(spec.Tasks),
		Passed:           passedCount,
		Cached:           cachedCount,
		Failed:           failedCount,
		Retried:          retriedCount,
		CompletenessOK:   completenessOK,
		MissingArtifacts: missingArtifacts,
		WallMS:           wallMS,
		SumTaskMS:        sumTaskMS,
		Speedup:          computeSpeedup(sumTaskNS, wallDuration.Nanoseconds()),
		StateFile:        stateFile,
		Tasks:            results,
	}, nil
}

func executeDAGTask(ctx context.Context, task TaskSpec, outDir string) (TaskResult, int64, bool) {
	logPath := filepath.Join(outDir, safeFilename(task.ID)+".log")
	maxAttempts := 1 + task.Retries
	start := time.Now()
	var lastErr string
	attempts := 0

	for attempt := 1; attempt <= maxAttempts; attempt++ {
		attempts = attempt
		appendLog := attempt > 1
		err := runShellCmd(ctx, task.Cmd, task.Cwd, task.Env, task.TimeoutMS, logPath, appendLog)
		if err != nil {
			lastErr = fmt.Sprintf("cmd failed: %v", err)
			continue
		}
		if strings.TrimSpace(task.VerifyCmd) != "" {
			if err := runShellCmd(ctx, task.VerifyCmd, task.Cwd, task.Env, task.TimeoutMS, logPath, true); err != nil {
				lastErr = fmt.Sprintf("verify_cmd failed: %v", err)
				continue
			}
		}
		if missing := missingTaskArtifacts(task); len(missing) > 0 {
			lastErr = fmt.Sprintf("missing or empty artifacts: %s", strings.Join(missing, ", "))
			continue
		}
		dur := time.Since(start)
		return TaskResult{
			ID:         task.ID,
			Status:     "PASS",
			Attempts:   attempts,
			DurationMS: dur.Milliseconds(),
			LogFile:    logPath,
			Error:      "",
		}, dur.Nanoseconds(), true
	}

	dur := time.Since(start)
	return TaskResult{
		ID:         task.ID,
		Status:     "FAIL",
		Attempts:   attempts,
		DurationMS: dur.Milliseconds(),
		LogFile:    logPath,
		Error:      lastErr,
	}, dur.Nanoseconds(), false
}
