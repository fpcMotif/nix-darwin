package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"time"
)

type CensusOptions struct {
	Since   string
	Until   string
	Out     string
	Compare string
}

type decimal float64

func rounded(value float64, places int) *decimal {
	parsed, _ := strconv.ParseFloat(strconv.FormatFloat(value, 'f', places, 64), 64)
	result := decimal(parsed)
	return &result
}

func (d decimal) MarshalJSON() ([]byte, error) {
	text := strconv.FormatFloat(float64(d), 'f', -1, 64)
	if !strings.Contains(text, ".") {
		text += ".0"
	}
	return []byte(text), nil
}

type censusSummary struct {
	Window struct {
		Since string `json:"since"`
		Until string `json:"until"`
		Files int    `json:"files"`
	} `json:"window"`
	Populations ordered[tally] `json:"populations"`
	Denials     struct {
		Total      int            `json:"total"`
		Per1kBash  *decimal       `json:"per_1k_bash"`
		ByHook     tally          `json:"by_hook"`
		ByRule     ordered[tally] `json:"by_rule"`
		ByScope    tally          `json:"by_scope"`
		Reconciled bool           `json:"reconciled"`
	} `json:"denials"`
	Loops struct {
		Sequential       int `json:"sequential"`
		ParallelSiblings int `json:"parallel_siblings"`
	} `json:"loops"`
	Avoidable struct {
		RetiredRules int      `json:"retired_rules"`
		Loops        int      `json:"loops"`
		Per1kBash    *decimal `json:"per_1k_bash"`
	} `json:"avoidable"`
	DenyToNext struct {
		N        int      `json:"n"`
		MedianS  *decimal `json:"median_s"`
		TotalMin *decimal `json:"total_min"`
	} `json:"deny_to_next"`
	FirstChoice struct {
		BashFirstWord tally `json:"bash_first_word"`
		NativeTools   tally `json:"native_tools"`
	} `json:"first_choice"`
	Models ordered[modelCensus] `json:"models"`
	Tasks  struct {
		Main     taskCensus `json:"main"`
		Subagent taskCensus `json:"subagent"`
	} `json:"tasks"`
}

type modelCensus struct {
	Bash    int `json:"bash"`
	Denials int `json:"denials"`
}

type taskCensus struct {
	N                      int      `json:"n"`
	CompletedShare         *decimal `json:"completed_share,omitempty"`
	InterruptedShare       *decimal `json:"interrupted_share,omitempty"`
	MedianMin              *decimal `json:"median_min,omitempty"`
	MedianMinWithDenial    *decimal `json:"median_min_with_denial,omitempty"`
	MedianMinWithoutDenial *decimal `json:"median_min_without_denial,omitempty"`
	ShareWithDenial        *decimal `json:"share_with_denial,omitempty"`
}

type censusTotals struct {
	files       int
	populations ordered[tally]
	firstWords  tally
	native      tally
	modelBash   tally
	denials     []denial
	tasks       map[string][]censusTask
}

func RunHookCensus(root string, opts CensusOptions) error {
	since, err := time.ParseInLocation(time.DateOnly, opts.Since, time.Local)
	if err != nil {
		return fmt.Errorf("--since must be YYYY-MM-DD")
	}
	if _, err := time.Parse(time.DateOnly, opts.Until); err != nil {
		return fmt.Errorf("--until must be YYYY-MM-DD")
	}
	home, err := os.UserHomeDir()
	if err != nil {
		return err
	}
	files, err := transcriptsSince(root, since)
	if err != nil {
		return err
	}
	window := censusWindow{since: opts.Since, until: opts.Until}
	totals := censusTotals{files: len(files), tasks: make(map[string][]censusTask)}
	err = parseInOrder(files, func(file Transcript) (*fileCensus, error) {
		return readCensus(file.Path, home, window)
	}, totals.add)
	if err != nil {
		return err
	}

	summary, err := indentedJSON(totals.summarize(window))
	if err != nil {
		return err
	}
	if opts.Out != "" {
		if err := writeCensus(opts.Out, summary, totals.denials); err != nil {
			return err
		}
	}
	if opts.Compare != "" {
		return compareCensus(os.Stdout, opts.Compare, summary)
	}
	_, err = os.Stdout.Write(summary)
	return err
}

func transcriptsSince(root string, since time.Time) ([]Transcript, error) {
	files, err := ListTranscripts(root)
	if err != nil {
		return nil, err
	}
	var recent []Transcript
	for _, file := range files {
		info, err := os.Stat(file.Path)
		if err != nil {
			return nil, err
		}
		if !info.ModTime().Before(since) {
			recent = append(recent, file)
		}
	}
	return recent, nil
}

func (t *censusTotals) add(file *fileCensus) {
	if len(file.calls.keys) > 0 {
		calls := t.populations.values[file.scope]
		calls.merge(file.calls)
		t.populations.set(file.scope, calls)
	}
	t.firstWords.merge(file.firstWords)
	t.native.merge(file.native)
	t.modelBash.merge(file.modelBash)
	t.denials = append(t.denials, file.denials...)
	t.tasks[file.scope] = append(t.tasks[file.scope], file.tasks...)
}

var retiredRules = []string{"shell.cat", "shell.perl", "search.alternation", "search.grep", "read.long_file"}

func (t *censusTotals) summarize(window censusWindow) *censusSummary {
	s := &censusSummary{}
	s.Window.Since, s.Window.Until, s.Window.Files = window.since, window.until, t.files

	var all tally
	all.add("bash", 0)
	all.add("tool_calls", 0)
	for _, calls := range t.populations.values {
		all.merge(calls)
	}
	s.Populations.set("all", all)
	for _, scope := range t.populations.keys {
		s.Populations.set(scope, t.populations.values[scope])
	}
	bash := all.values["bash"]
	per1k := func(n int) *decimal {
		if bash == 0 {
			return nil
		}
		return rounded(1000*float64(n)/float64(bash), 1)
	}

	denied := make(map[string]bool)
	for _, d := range t.denials {
		denied[d.id] = true
	}
	var byHook, byRule, modelDenials tally
	ruleHooks := make(map[string]string)
	var gaps []float64
	waited := 0.0
	for _, d := range t.denials {
		rule := d.example.Rule
		byHook.add(d.hook, 1)
		byRule.add(rule, 1)
		modelDenials.add(d.example.Model, 1)
		s.Denials.ByScope.add(d.example.Scope, 1)
		if ruleHooks[rule] == "" {
			ruleHooks[rule] = d.hook
		}
		if slices.Contains(retiredRules, rule) {
			s.Avoidable.RetiredRules++
		}
		if d.sibling {
			s.Loops.ParallelSiblings++
		} else if denied[d.laterID] {
			s.Loops.Sequential++
		}
		if d.gap != nil && *d.gap >= 0 && *d.gap < 600 {
			gaps = append(gaps, *d.gap)
			waited += *d.gap
		}
	}

	s.Denials.Total = len(t.denials)
	s.Denials.Per1kBash = per1k(len(t.denials))
	s.Denials.ByHook = byHook.mostCommon(len(byHook.keys))
	for _, rule := range byRule.mostCommon(len(byRule.keys)).keys {
		rules := s.Denials.ByRule.values[ruleHooks[rule]]
		rules.add(rule, byRule.values[rule])
		s.Denials.ByRule.set(ruleHooks[rule], rules)
	}
	s.Denials.Reconciled = true
	for hook, n := range byHook.values {
		if s.Denials.ByRule.values[hook].total() != n {
			s.Denials.Reconciled = false
		}
	}
	s.Avoidable.Loops = s.Loops.Sequential
	s.Avoidable.Per1kBash = per1k(s.Avoidable.RetiredRules + s.Loops.Sequential)
	s.DenyToNext.N = len(gaps)
	if len(gaps) > 0 {
		s.DenyToNext.MedianS = rounded(median(gaps), 1)
	}
	s.DenyToNext.TotalMin = rounded(waited/60, 1)
	s.FirstChoice.BashFirstWord = t.firstWords.mostCommon(30)
	s.FirstChoice.NativeTools = t.native.mostCommon(15)
	for _, model := range t.modelBash.mostCommon(len(t.modelBash.keys)).keys {
		if n := t.modelBash.values[model]; n >= 100 {
			s.Models.set(model, modelCensus{Bash: n, Denials: modelDenials.values[model]})
		}
	}
	s.Tasks.Main = summarizeTasks(t.tasks["main"])
	s.Tasks.Subagent = summarizeTasks(t.tasks["subagent"])
	return s
}

func summarizeTasks(tasks []censusTask) taskCensus {
	if len(tasks) == 0 {
		return taskCensus{}
	}
	var outcomes tally
	var minutes, with, without []float64
	for _, task := range tasks {
		outcomes.add(task.outcome, 1)
		minutes = append(minutes, task.minutes)
		if task.denials > 0 {
			with = append(with, task.minutes)
		} else {
			without = append(without, task.minutes)
		}
	}
	share := func(n int) *decimal { return rounded(float64(n)/float64(len(tasks)), 3) }
	return taskCensus{
		N:                      len(tasks),
		CompletedShare:         share(outcomes.values["completed"]),
		InterruptedShare:       share(outcomes.values["interrupted"]),
		MedianMin:              rounded(median(minutes), 2),
		MedianMinWithDenial:    rounded(median(with), 2),
		MedianMinWithoutDenial: rounded(median(without), 2),
		ShareWithDenial:        share(len(with)),
	}
}

func median(values []float64) float64 {
	if len(values) == 0 {
		return 0
	}
	sorted := slices.Sorted(slices.Values(values))
	middle := len(sorted) / 2
	if len(sorted)%2 == 1 {
		return sorted[middle]
	}
	return (sorted[middle-1] + sorted[middle]) / 2
}

func indentedJSON(value any) ([]byte, error) {
	var out bytes.Buffer
	encoder := json.NewEncoder(&out)
	encoder.SetEscapeHTML(false)
	encoder.SetIndent("", " ")
	err := encoder.Encode(value)
	return out.Bytes(), err
}

func writeCensus(dir string, summary []byte, denials []denial) error {
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return err
	}
	if err := os.WriteFile(filepath.Join(dir, "summary.json"), summary, 0o644); err != nil {
		return err
	}
	var examples []denialExample
	kept := make(map[string]int)
	for _, d := range denials {
		if kept[d.example.Rule] < 3 {
			kept[d.example.Rule]++
			examples = append(examples, d.example)
		}
	}
	slices.SortStableFunc(examples, func(a, b denialExample) int { return strings.Compare(a.Rule, b.Rule) })
	var out bytes.Buffer
	encoder := json.NewEncoder(&out)
	encoder.SetEscapeHTML(false)
	for _, example := range examples {
		if err := encoder.Encode(example); err != nil {
			return err
		}
	}
	return os.WriteFile(filepath.Join(dir, "representative.jsonl"), out.Bytes(), 0o644)
}

var censusHeadlines = []struct {
	label string
	path  []string
}{
	{"bash calls", []string{"populations", "all", "bash"}},
	{"denials per 1k bash", []string{"denials", "per_1k_bash"}},
	{"avoidable retries per 1k bash", []string{"avoidable", "per_1k_bash"}},
	{"loops", []string{"loops", "sequential"}},
	{"median deny->next s", []string{"deny_to_next", "median_s"}},
	{"main tasks completed share", []string{"tasks", "main", "completed_share"}},
	{"main task median min", []string{"tasks", "main", "median_min"}},
	{"subagent runs completed share", []string{"tasks", "subagent", "completed_share"}},
}

func compareCensus(w io.Writer, baselinePath string, summary []byte) error {
	saved, err := os.ReadFile(baselinePath)
	if err != nil {
		return err
	}
	baseline, err := decodeCensus(saved)
	if err != nil {
		return fmt.Errorf("%s: %w", baselinePath, err)
	}
	current, err := decodeCensus(summary)
	if err != nil {
		return err
	}
	fmt.Fprintf(w, "%-34s %10s %10s\n", "metric", "baseline", "now")
	for _, headline := range censusHeadlines {
		fmt.Fprintf(w, "%-34s %10s %10s\n", headline.label,
			shown(dig(baseline, headline.path...), "None"), shown(dig(current, headline.path...), "None"))
	}
	before, now := dig(baseline, "denials", "by_rule"), dig(current, "denials", "by_rule")
	for _, hook := range sharedKeys(before, now) {
		for _, rule := range sharedKeys(dig(before, hook), dig(now, hook)) {
			fmt.Fprintf(w, "  %-32s %10s %10s\n", rule, shown(dig(before, hook, rule), "0"), shown(dig(now, hook, rule), "0"))
		}
	}
	return nil
}

func decodeCensus(data []byte) (any, error) {
	decoder := json.NewDecoder(bytes.NewReader(data))
	decoder.UseNumber()
	var value any
	err := decoder.Decode(&value)
	return value, err
}

func dig(value any, path ...string) any {
	for _, key := range path {
		object, _ := value.(map[string]any)
		value = object[key]
	}
	return value
}

func shown(value any, missing string) string {
	if value == nil {
		return missing
	}
	return fmt.Sprint(value)
}

func sharedKeys(values ...any) []string {
	var keys []string
	for _, value := range values {
		object, _ := value.(map[string]any)
		for key := range object {
			keys = append(keys, key)
		}
	}
	slices.Sort(keys)
	return slices.Compact(keys)
}
