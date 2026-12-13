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

type ShardSpec struct {
	ShardID    string `json:"shard_id"`
	InputFile  string `json:"input_file"`
	OutputFile string `json:"output_file"`
	Workspace  string `json:"workspace"`
}

type FanoutManifest struct {
	CmdTemplate    string      `json:"cmd_template"`
	Workspace      string      `json:"workspace"`
	RequiredFields []string    `json:"required_fields"`
	Concurrency    int         `json:"concurrency"`
	MaxRetries     int         `json:"max_retries"`
	Shards         []ShardSpec `json:"shards"`
}

type ShardResult struct {
	ShardID    string `json:"shard_id"`
	Status     string `json:"status"`
	Attempts   int    `json:"attempts"`
	DurationMS int64  `json:"duration_ms"`
	LogFile    string `json:"log_file"`
	OutputFile string `json:"output_file"`
	Error      string `json:"error"`
}

type FanoutState struct {
	Shards []ShardResult `json:"shards"`
}

type FanoutSummary struct {
	Total          int           `json:"total"`
	Passed         int           `json:"passed"`
	Cached         int           `json:"cached"`
	Failed         int           `json:"failed"`
	Retried        int           `json:"retried"`
	CompletenessOK bool          `json:"completeness_ok"`
	MissingShards  []string      `json:"missing_shards"`
	WallMS         int64         `json:"wall_ms"`
	SumTaskMS      int64         `json:"sum_task_ms"`
	Speedup        float64       `json:"speedup"`
	StateFile      string        `json:"state_file"`
	Shards         []ShardResult `json:"shards"`
}

type fanoutOptions struct {
	Concurrency    int
	ConcurrencySet bool
	MaxRetries     int
	MaxRetriesSet  bool
	ResumePath     string
	OutDir         string
}

func cmdFanout(args []string) (bool, error) {
	var concStr, retriesStr, resumePath, outDir, specJSON string
	pos, seen, err := parseArgs(args, map[string]*string{
		"--concurrency": &concStr,
		"--max-retries": &retriesStr,
		"--resume":      &resumePath,
		"--out-dir":     &outDir,
		"--spec":        &specJSON,
	})
	if err != nil {
		return false, err
	}
	raw, source, err := readSpecBytes(pos, specJSON, seen["--spec"], "fanout", "manifest.json")
	if err != nil {
		return false, err
	}
	opts := fanoutOptions{
		ResumePath: resumePath,
		OutDir:     outDir,
	}
	if seen["--concurrency"] {
		opts.Concurrency, err = parsePositiveInt(concStr, "--concurrency")
		if err != nil {
			return false, err
		}
		opts.ConcurrencySet = true
	}
	if seen["--max-retries"] {
		opts.MaxRetries, err = parseNonNegInt(retriesStr, "--max-retries")
		if err != nil {
			return false, err
		}
		opts.MaxRetriesSet = true
	}

	manifest, err := parseFanoutManifestBytes(raw, source)
	if err != nil {
		return false, err
	}
	summary, err := RunFanout(context.Background(), manifest, opts)
	if err != nil {
		return false, err
	}
	if err := emitCompactJSON(summary); err != nil {
		return false, err
	}
	return !summary.CompletenessOK || summary.Failed != 0, nil
}

func parseFanoutManifestBytes(data []byte, source string) (FanoutManifest, error) {
	var m FanoutManifest
	if err := json.Unmarshal(data, &m); err != nil {
		return FanoutManifest{}, fmt.Errorf("parse %s: %w", source, err)
	}
	return m, nil
}

func LoadFanoutManifest(path string) (FanoutManifest, error) {
	data, source, err := readPathOrStdin(path)
	if err != nil {
		return FanoutManifest{}, err
	}
	return parseFanoutManifestBytes(data, source)
}

func deduplicateShardVerdicts(records []ShardResult) map[string]ShardResult {
	out := make(map[string]ShardResult, len(records))
	for _, r := range records {
		if r.ShardID == "" {
			continue
		}
		prev, exists := out[r.ShardID]
		rValid := r.Status == "PASS" || r.Status == "CACHED"
		prevValid := exists && (prev.Status == "PASS" || prev.Status == "CACHED")
		if !exists || rValid || !prevValid {
			out[r.ShardID] = r
		}
	}
	return out
}

func loadFanoutState(path string) (map[string]ShardResult, error) {
	if path == "" {
		return map[string]ShardResult{}, nil
	}
	data, err := os.ReadFile(path)
	if err != nil {
		if errors.Is(err, os.ErrNotExist) {
			return map[string]ShardResult{}, nil
		}
		return nil, err
	}
	if len(strings.TrimSpace(string(data))) == 0 {
		return map[string]ShardResult{}, nil
	}
	var st FanoutState
	if err := json.Unmarshal(data, &st); err == nil && st.Shards != nil {
		return deduplicateShardVerdicts(st.Shards), nil
	}
	var list []ShardResult
	if err := json.Unmarshal(data, &list); err != nil {
		return nil, fmt.Errorf("parse state %s: %w", path, err)
	}
	return deduplicateShardVerdicts(list), nil
}

func isSafeBareArg(s string) bool {
	if s == "" {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
			c == '_' || c == '.' || c == '/' || c == ':' || c == '-' {
			continue
		}
		return false
	}
	return true
}

func shellQuote(s string) string {
	if isSafeBareArg(s) {
		return s
	}
	return "'" + strings.ReplaceAll(s, "'", "'\"'\"'") + "'"
}

func escapeInsideDoubleQuotes(s string) string {
	r := strings.NewReplacer("\\", "\\\\", "\"", "\\\"", "$", "\\$", "`", "\\`")
	return r.Replace(s)
}

func substituteTemplate(tmpl string, shard ShardSpec, workspace, inputFile, outputFile string) string {
	vals := map[string]string{
		"{shard_id}":    shard.ShardID,
		"{input_file}":  inputFile,
		"{output_file}": outputFile,
		"{workspace}":   workspace,
	}
	var out strings.Builder
	out.Grow(len(tmpl) + 64)
	for i := 0; i < len(tmpl); {
		matched := ""
		for k := range vals {
			if strings.HasPrefix(tmpl[i:], k) {
				matched = k
				break
			}
		}
		if matched == "" {
			out.WriteByte(tmpl[i])
			i++
			continue
		}
		val := vals[matched]
		prev := byte(0)
		next := byte(0)
		if i > 0 {
			prev = tmpl[i-1]
		}
		if i+len(matched) < len(tmpl) {
			next = tmpl[i+len(matched)]
		}
		if prev == '\'' && next == '\'' {
			out.WriteString(strings.ReplaceAll(val, "'", "'\"'\"'"))
		} else if prev == '"' && next == '"' {
			out.WriteString(escapeInsideDoubleQuotes(val))
		} else {
			out.WriteString(shellQuote(val))
		}
		i += len(matched)
	}
	return out.String()
}

func validateShardOutput(outputPath string, requiredFields []string) error {
	if strings.TrimSpace(outputPath) == "" {
		return fmt.Errorf("missing output_file path")
	}
	data, err := os.ReadFile(outputPath)
	if err != nil {
		return fmt.Errorf("read output %s: %w", outputPath, err)
	}
	if len(strings.TrimSpace(string(data))) == 0 {
		return fmt.Errorf("empty output %s", outputPath)
	}
	var obj map[string]any
	if err := json.Unmarshal(data, &obj); err != nil {
		return fmt.Errorf("invalid JSON in %s: %w", outputPath, err)
	}
	if obj == nil {
		return fmt.Errorf("output %s is not a JSON object", outputPath)
	}
	for _, field := range requiredFields {
		v, ok := obj[field]
		if !ok || v == nil {
			return fmt.Errorf("output %s missing required field %q", outputPath, field)
		}
	}
	return nil
}

func deduplicateManifestShards(shards []ShardSpec) ([]ShardSpec, error) {
	indexByID := make(map[string]int, len(shards))
	out := make([]ShardSpec, 0, len(shards))
	for i, s := range shards {
		if strings.TrimSpace(s.ShardID) == "" {
			return nil, fmt.Errorf("shard at index %d has empty shard_id", i)
		}
		if idx, exists := indexByID[s.ShardID]; exists {
			out[idx] = s
		} else {
			indexByID[s.ShardID] = len(out)
			out = append(out, s)
		}
	}
	return out, nil
}

func RunFanout(ctx context.Context, manifest FanoutManifest, opts fanoutOptions) (FanoutSummary, error) {
	if strings.TrimSpace(manifest.CmdTemplate) == "" {
		return FanoutSummary{}, fmt.Errorf("manifest has empty cmd_template")
	}
	if len(manifest.Shards) == 0 {
		return FanoutSummary{}, fmt.Errorf("manifest has no shards")
	}
	shards, err := deduplicateManifestShards(manifest.Shards)
	if err != nil {
		return FanoutSummary{}, err
	}

	concurrency := defaultConcurrency()
	if manifest.Concurrency > 0 {
		concurrency = manifest.Concurrency
	}
	if opts.ConcurrencySet {
		concurrency = opts.Concurrency
	}
	if concurrency > len(shards) {
		concurrency = len(shards)
	}

	maxRetries := manifest.MaxRetries
	if maxRetries < 0 {
		maxRetries = 0
	}
	if opts.MaxRetriesSet {
		maxRetries = opts.MaxRetries
	}

	outDir, _, err := prepareOutDir(opts.OutDir)
	if err != nil {
		return FanoutSummary{}, err
	}

	priorState, err := loadFanoutState(opts.ResumePath)
	if err != nil {
		return FanoutSummary{}, err
	}

	stateFile := ""
	if opts.ResumePath != "" {
		stateFile = opts.ResumePath
	} else if opts.OutDir != "" {
		stateFile = filepath.Join(outDir, "state.json")
	}

	results := make([]ShardResult, len(shards))
	pendingIndices := make([]int, 0, len(shards))
	resolvedOutputs := make([]string, len(shards))
	resolvedInputs := make([]string, len(shards))
	resolvedWorkspaces := make([]string, len(shards))

	for i, s := range shards {
		ws := s.Workspace
		if ws == "" {
			ws = manifest.Workspace
		}
		inFile := resolvePath(ws, s.InputFile)
		outFile := resolvePath(ws, s.OutputFile)
		resolvedWorkspaces[i] = ws
		resolvedInputs[i] = inFile
		resolvedOutputs[i] = outFile

		prior, hasPrior := priorState[s.ShardID]
		priorOK := hasPrior && (prior.Status == "PASS" || prior.Status == "CACHED")
		if opts.ResumePath != "" && priorOK && validateShardOutput(outFile, manifest.RequiredFields) == nil {
			results[i] = ShardResult{
				ShardID:    s.ShardID,
				Status:     "CACHED",
				Attempts:   0,
				DurationMS: 0,
				LogFile:    prior.LogFile,
				OutputFile: outFile,
				Error:      "",
			}
		} else {
			pendingIndices = append(pendingIndices, i)
		}
	}

	wallStart := time.Now()
	sumNSByIdx := make([]int64, len(shards))

	if len(pendingIndices) > 0 {
		jobs := make(chan int, len(pendingIndices))
		for _, idx := range pendingIndices {
			jobs <- idx
		}
		close(jobs)

		workers := concurrency
		if workers > len(pendingIndices) {
			workers = len(pendingIndices)
		}
		var wg sync.WaitGroup
		for w := 0; w < workers; w++ {
			wg.Add(1)
			go func() {
				defer wg.Done()
				for idx := range jobs {
					res, durNS := executeFanoutShard(
						ctx,
						manifest.CmdTemplate,
						shards[idx],
						resolvedWorkspaces[idx],
						resolvedInputs[idx],
						resolvedOutputs[idx],
						manifest.RequiredFields,
						maxRetries,
						outDir,
					)
					results[idx] = res
					sumNSByIdx[idx] = durNS
				}
			}()
		}
		wg.Wait()
	}

	wallDuration := time.Since(wallStart)
	wallMS := wallDuration.Milliseconds()
	verdictMap := deduplicateShardVerdicts(results)

	finalResults := make([]ShardResult, len(shards))
	missingShards := make([]string, 0)
	var sumTaskMS, sumTaskNS int64
	var passedCount, cachedCount, failedCount, retriedCount int

	for i, s := range shards {
		res, ok := verdictMap[s.ShardID]
		if !ok {
			res = ShardResult{
				ShardID:    s.ShardID,
				Status:     "FAIL",
				OutputFile: resolvedOutputs[i],
				Error:      "missing shard verdict",
			}
		}
		finalResults[i] = res
		sumTaskMS += res.DurationMS
		sumTaskNS += sumNSByIdx[i]
		if res.Attempts > 1 {
			retriedCount++
		}
		valid := (res.Status == "PASS" || res.Status == "CACHED") &&
			validateShardOutput(resolvedOutputs[i], manifest.RequiredFields) == nil
		if res.Status == "PASS" && valid {
			passedCount++
		} else if res.Status == "CACHED" && valid {
			cachedCount++
		} else {
			if res.Status == "PASS" || res.Status == "CACHED" {
				res.Status = "FAIL"
				if err := validateShardOutput(resolvedOutputs[i], manifest.RequiredFields); err != nil {
					res.Error = err.Error()
				}
				finalResults[i] = res
			}
			failedCount++
			missingShards = append(missingShards, s.ShardID)
		}
	}

	completenessOK := len(missingShards) == 0 && failedCount == 0

	if stateFile != "" {
		if err := writeJSONAtomic(stateFile, FanoutState{Shards: finalResults}); err != nil {
			return FanoutSummary{}, err
		}
	}

	return FanoutSummary{
		Total:          len(shards),
		Passed:         passedCount,
		Cached:         cachedCount,
		Failed:         failedCount,
		Retried:        retriedCount,
		CompletenessOK: completenessOK,
		MissingShards:  missingShards,
		WallMS:         wallMS,
		SumTaskMS:      sumTaskMS,
		Speedup:        computeSpeedup(sumTaskNS, wallDuration.Nanoseconds()),
		StateFile:      stateFile,
		Shards:         finalResults,
	}, nil
}

func executeFanoutShard(
	ctx context.Context,
	cmdTemplate string,
	shard ShardSpec,
	workspace string,
	inputFile string,
	outputFile string,
	requiredFields []string,
	maxRetries int,
	outDir string,
) (ShardResult, int64) {
	logPath := filepath.Join(outDir, safeFilename(shard.ShardID)+".log")
	cmdStr := substituteTemplate(cmdTemplate, shard, workspace, inputFile, outputFile)
	if outputFile != "" {
		_ = os.MkdirAll(filepath.Dir(outputFile), 0o755)
	}
	env := map[string]string{
		"SWARM_SHARD_ID":    shard.ShardID,
		"SWARM_INPUT_FILE":  inputFile,
		"SWARM_OUTPUT_FILE": outputFile,
		"SWARM_WORKSPACE":   workspace,
	}

	maxAttempts := 1 + maxRetries
	start := time.Now()
	var lastErr string
	attempts := 0

	for attempt := 1; attempt <= maxAttempts; attempt++ {
		attempts = attempt
		err := runShellCmd(ctx, cmdStr, workspace, env, 0, logPath, attempt > 1)
		if err != nil {
			lastErr = fmt.Sprintf("cmd failed: %v", err)
			continue
		}
		if err := validateShardOutput(outputFile, requiredFields); err != nil {
			lastErr = err.Error()
			continue
		}
		dur := time.Since(start)
		return ShardResult{
			ShardID:    shard.ShardID,
			Status:     "PASS",
			Attempts:   attempts,
			DurationMS: dur.Milliseconds(),
			LogFile:    logPath,
			OutputFile: outputFile,
			Error:      "",
		}, dur.Nanoseconds()
	}

	dur := time.Since(start)
	return ShardResult{
		ShardID:    shard.ShardID,
		Status:     "FAIL",
		Attempts:   attempts,
		DurationMS: dur.Milliseconds(),
		LogFile:    logPath,
		OutputFile: outputFile,
		Error:      lastErr,
	}, dur.Nanoseconds()
}
