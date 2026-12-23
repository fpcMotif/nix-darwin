package main

import (
	"encoding/json"
	"errors"
	"os"
	"regexp"
	"slices"
	"strings"
	"time"
)

type censusRow struct {
	Type        string    `json:"type"`
	Timestamp   string    `json:"timestamp"`
	IsMeta      BoolValue `json:"isMeta"`
	IsSidechain BoolValue `json:"isSidechain"`
	Message     struct {
		ID      string               `json:"id"`
		Model   string               `json:"model"`
		Content Content[censusBlock] `json:"content"`
	} `json:"message"`
}

type censusBlock struct {
	Type      string `json:"type"`
	Text      string `json:"text"`
	Name      string `json:"name"`
	ID        string `json:"id"`
	ToolUseID string `json:"tool_use_id"`
	Input     struct {
		Command  JSONString `json:"command"`
		FilePath JSONString `json:"file_path"`
	} `json:"input"`
	Content Content[censusBlock] `json:"content"`
}

func contentProse(content Content[censusBlock]) string {
	if content.Text != nil {
		return *content.Text
	}
	var parts []string
	for _, block := range content.Blocks {
		if block.Type == "text" {
			parts = append(parts, block.Text)
		}
	}
	return strings.Join(parts, "\n")
}

type censusWindow struct {
	since string
	until string
}

func (w censusWindow) covers(timestamp string) bool {
	day := timestamp[:min(10, len(timestamp))]
	return day != "" && w.since <= day && day <= w.until
}

type toolUse struct {
	tool     string
	target   string
	message  string
	model    string
	at       time.Time
	inWindow bool
}

type refusal struct {
	row     int
	useID   string
	hook    string
	message string
}

type denial struct {
	id      string
	hook    string
	laterID string
	sibling bool
	gap     *float64
	example denialExample
}

type denialExample struct {
	Rule    string `json:"rule"`
	Scope   string `json:"scope"`
	Model   string `json:"model"`
	Tool    string `json:"tool"`
	Input   string `json:"input"`
	Message string `json:"message"`
}

type rowFacts struct {
	kind        string
	at          time.Time
	inWindow    bool
	prompt      bool
	interrupted bool
	hasText     bool
	hasToolUse  bool
}

type censusTask struct {
	minutes float64
	outcome string
	denials int
}

type fileCensus struct {
	scope      string
	calls      tally
	firstWords tally
	native     tally
	modelBash  tally
	denials    []denial
	tasks      []censusTask
}

type censusReader struct {
	window   censusWindow
	home     string
	census   *fileCensus
	rows     []rowFacts
	uses     map[string]toolUse
	order    []string
	position map[string]int
	refusals []refusal
	model    string
}

var censusKeys = readKeys{"type", "timestamp", "id", "model", "content", "text", "name", "tool_use_id", "command", "file_path"}

var refusalPattern = regexp.MustCompile(`(?s)^(?:PreToolUse|PostToolUse):?[\w|]* hook error: (?:\[([^\]]+)\]: ?)?(.*)`)

func readCensus(path, home string, window censusWindow) (*fileCensus, error) {
	scope := "main"
	if slices.Contains(strings.Split(path, string(os.PathSeparator)), "subagents") {
		scope = "subagent"
	}
	r := censusReader{
		window:   window,
		home:     home,
		census:   &fileCensus{scope: scope},
		uses:     make(map[string]toolUse),
		position: make(map[string]int),
	}
	long := blanker{keys: censusKeys}
	err := scanLines(path, func(_ int, line []byte) error {
		var row censusRow
		var mismatch *json.UnmarshalTypeError
		if err := json.Unmarshal(long.cut(line), &row); err != nil && !errors.As(err, &mismatch) {
			return nil
		}
		r.addRow(&row)
		return nil
	})
	if err != nil {
		return nil, err
	}
	denied := r.collectDenials()
	if scope == "subagent" {
		r.addSubagentTask()
	} else {
		r.addMainTasks(denied)
	}
	return r.census, nil
}

func (r *censusReader) addRow(row *censusRow) {
	at, _ := parseTimestamp(row.Timestamp)
	facts := rowFacts{kind: row.Type, at: at.Truncate(time.Microsecond), inWindow: r.window.covers(row.Timestamp)}
	hasToolResult := false
	for _, block := range row.Message.Content.Blocks {
		facts.hasText = facts.hasText || block.Type == "text"
		facts.hasToolUse = facts.hasToolUse || block.Type == "tool_use"
		hasToolResult = hasToolResult || block.Type == "tool_result"
	}
	switch row.Type {
	case "assistant":
		if row.Message.Model != "" {
			r.model = row.Message.Model
		}
		for _, block := range row.Message.Content.Blocks {
			if block.Type == "tool_use" {
				r.addToolUse(block, row.Message.ID, facts)
			}
		}
	case "user":
		text := contentProse(row.Message.Content)
		facts.interrupted = strings.HasPrefix(text, "[Request interrupted")
		facts.prompt = !row.IsMeta.Bool() && !row.IsSidechain.Bool() && !hasToolResult && isTypedPrompt(text)
		for _, block := range row.Message.Content.Blocks {
			if block.Type != "tool_result" {
				continue
			}
			if match := refusalPattern.FindStringSubmatch(strings.TrimSpace(contentProse(block.Content))); match != nil {
				r.refusals = append(r.refusals, refusal{row: len(r.rows), useID: block.ToolUseID, hook: match[1], message: match[2]})
			}
		}
	}
	r.rows = append(r.rows, facts)
}

func isTypedPrompt(text string) bool {
	text = strings.TrimSpace(text)
	return text != "" && !strings.HasPrefix(text, "<task-notification") &&
		!strings.HasPrefix(text, "[Request interrupted") && !strings.HasPrefix(text, "<system-reminder")
}

func (r *censusReader) addToolUse(block censusBlock, message string, facts rowFacts) {
	command := block.Input.Command.Value
	target := command
	if target == "" {
		target = block.Input.FilePath.Value
	}
	r.uses[block.ID] = toolUse{
		tool:     block.Name,
		target:   target,
		message:  message,
		model:    r.model,
		at:       facts.at,
		inWindow: facts.inWindow,
	}
	r.position[block.ID] = len(r.order)
	r.order = append(r.order, block.ID)
	if !facts.inWindow {
		return
	}
	r.census.calls.add("tool_calls", 1)
	if block.Name != "Bash" {
		r.census.native.add(block.Name, 1)
		return
	}
	r.census.calls.add("bash", 1)
	r.census.modelBash.add(r.model, 1)
	r.census.firstWords.add(firstWord(command), 1)
}

func (r *censusReader) collectDenials() []int {
	var rows []int
	for _, refused := range r.refusals {
		use := r.uses[refused.useID]
		if !use.inWindow {
			continue
		}
		hook := hookName(refused.hook, use.tool)
		found := denial{
			id:   refused.useID,
			hook: hook,
			example: denialExample{
				Rule:    denialRule(hook, refused.message),
				Scope:   r.census.scope,
				Model:   use.model,
				Tool:    use.tool,
				Input:   clip(r.shorten(use.target), 300),
				Message: clip(r.shorten(firstLine(refused.message)), 200),
			},
		}
		following := r.order[r.position[refused.useID]+1:]
		if len(following) > 0 {
			next := r.uses[following[0]]
			found.sibling = next.message != "" && next.message == use.message
		}
		for _, id := range following {
			later := r.uses[id]
			if later.message == use.message {
				continue
			}
			found.laterID = id
			if !later.at.IsZero() && !use.at.IsZero() {
				gap := seconds(later.at.Sub(use.at))
				found.gap = &gap
			}
			break
		}
		r.census.denials = append(r.census.denials, found)
		rows = append(rows, refused.row)
	}
	return rows
}

func (r *censusReader) addSubagentTask() {
	var first, last time.Time
	outcome := "open"
	for _, row := range r.rows {
		if row.kind == "assistant" {
			outcome = "open"
			if row.hasText {
				outcome = "completed"
			}
		}
		if !row.inWindow || row.at.IsZero() {
			continue
		}
		if first.IsZero() || row.at.Before(first) {
			first = row.at
		}
		if row.at.After(last) {
			last = row.at
		}
	}
	if first.IsZero() {
		return
	}
	r.census.tasks = append(r.census.tasks, censusTask{
		minutes: seconds(last.Sub(first)) / 60,
		outcome: outcome,
		denials: len(r.census.denials),
	})
}

func (r *censusReader) addMainTasks(denied []int) {
	var starts []int
	for i, row := range r.rows {
		if row.prompt && row.inWindow {
			starts = append(starts, i)
		}
	}
	for k, start := range starts {
		end := len(r.rows)
		if k+1 < len(starts) {
			end = starts[k+1]
		}
		interrupted := false
		var last rowFacts
		for _, row := range r.rows[start:end] {
			interrupted = interrupted || row.interrupted
			if row.kind == "assistant" {
				last = row
			}
		}
		began := r.rows[start].at
		if began.IsZero() || last.at.IsZero() {
			continue
		}
		task := censusTask{minutes: seconds(last.at.Sub(began)) / 60, outcome: "open"}
		if interrupted {
			task.outcome = "interrupted"
		} else if last.hasText && !last.hasToolUse {
			task.outcome = "completed"
		}
		for _, row := range denied {
			if start <= row && row < end {
				task.denials++
			}
		}
		r.census.tasks = append(r.census.tasks, task)
	}
}

func (r *censusReader) shorten(text string) string {
	return strings.ReplaceAll(text, r.home, "~")
}

func seconds(d time.Duration) float64 {
	return float64(d.Microseconds()) / 1e6
}

func firstLine(text string) string {
	line, _, _ := strings.Cut(strings.TrimSpace(text), "\n")
	return line
}

func clip(text string, limit int) string {
	runes := []rune(text)
	return string(runes[:min(limit, len(runes))])
}

func pathName(path string) string {
	parts := strings.Split(path, "/")
	for _, part := range slices.Backward(parts) {
		if part != "" && part != "." {
			return part
		}
	}
	return ""
}

var (
	scriptName      = regexp.MustCompile(`([\w.-]+)\.sh\b`)
	assignment      = regexp.MustCompile(`^[A-Za-z_]\w*=`)
	commandPrefixes = []string{"sudo", "time", "nohup", "exec", "command", "env", "xargs", "&&", ";", "||"}
	pathlessHooks   = map[string]string{"Bash": "pre-bash", "Edit": "doc-lock", "Write": "doc-lock", "MultiEdit": "doc-lock"}
)

func hookName(command, tool string) string {
	if command == "" {
		if hook := pathlessHooks[tool]; hook != "" {
			return hook
		}
		return "browser-file-guard"
	}
	if match := scriptName.FindStringSubmatch(command); match != nil {
		return match[1]
	}
	words := strings.Fields(command)
	if len(words) == 0 {
		return "?"
	}
	if name := pathName(strings.Trim(words[0], `"'`)); name != "" {
		return name
	}
	return "?"
}

func firstWord(command string) string {
	words := strings.Fields(command)
	for len(words) > 0 {
		switch {
		case slices.Contains(commandPrefixes, words[0]) || assignment.MatchString(words[0]):
			words = words[1:]
		case len(words) >= 3 && words[0] == "cd" && (words[2] == "&&" || words[2] == ";"):
			words = words[3:]
		default:
			return pathName(words[0])
		}
	}
	return ""
}

type hookRule struct {
	name    string
	pattern *regexp.Regexp
}

var hookRules = []hookRule{
	{"shell.inline_write", regexp.MustCompile(`Inline script file writes|Inline scripts that call open|inline script that calls open`)},
	{"shell.sed_inplace", regexp.MustCompile(`in-place sed`)},
	{"shell.perl_inplace", regexp.MustCompile(`in-place (?:perl|ruby|awk)`)},
	{"shell.echo_write", regexp.MustCompile(`echo/printf into a file`)},
	{"shell.heredoc_write", regexp.MustCompile(`heredoc (?:redirected )?into a file`)},
	{"shell.python", regexp.MustCompile(`Bare Python|Python runs through uv|python3? -> uv run|use uv run`)},
	{"shell.cat_long", regexp.MustCompile(`cat/bat on >\d+ lines|shell-guard:.*has \d+ lines`)},
	{"shell.cat", regexp.MustCompile(`cat is denied|cat on a file`)},
	{"shell.sed", regexp.MustCompile(`sed is denied|sed on a file|sed ->`)},
	{"shell.sd", regexp.MustCompile(`\bsd\b.*denied|sd is not installed|sd ->`)},
	{"shell.find", regexp.MustCompile(`find denied|find is denied|find -> fd`)},
	{"shell.cd", regexp.MustCompile(`\bcd\b.*denied|instead of cd|cd -> z`)},
	{"shell.cp", regexp.MustCompile(`\bcp\b.*denied|cp -> fcp`)},
	{"shell.curl", regexp.MustCompile(`curl.*denied|fetch HTTP with 'ax URL'|use 'ax URL'|curl -> ax`)},
	{"shell.tsc", regexp.MustCompile(`tsc|eslint|prettier|oxlint`)},
	{"shell.jj_git", regexp.MustCompile(`\.jj|jj pr|jj workspace|jj git init|jj workspace add|git .* in a \.jj`)},
	{"shell.pipestatus", regexp.MustCompile(`PIPESTATUS|pipestatus`)},
	{"shell.perl", regexp.MustCompile(`perl one-liners`)},
	{"pr_body.missing", regexp.MustCompile(`pr-body-guard|gh pr create|PR body|## Summary`)},
	{"search.codedb_word", regexp.MustCompile(`'codedb word'|codedb word`)},
	{"search.umbrella", regexp.MustCompile(`umbrella`)},
	{"search.long_file", regexp.MustCompile(`has \d+ lines`)},
	{"search.alternation", regexp.MustCompile(`4\+ alternatives`)},
	{"search.grep", regexp.MustCompile(`plain grep`)},
	{"browser.file_url", regexp.MustCompile(`browser-file-guard|file://`)},
	{"read.long_file", regexp.MustCompile(`^read-guard`)},
	{"doclock.markdown", regexp.MustCompile(`is Markdown|Markdown edit denied`)},
	{"doclock.comments", regexp.MustCompile(`comments`)},
}

var hookFamilies = map[string][]string{
	"pre-bash":           {"pr_body.", "search.", "shell."},
	"shell-guard":        {"shell."},
	"search-guard":       {"search."},
	"pr-body-guard":      {"pr_body."},
	"browser-file-guard": {"browser."},
	"read-guard":         {"read."},
	"doc-lock":           {"doclock."},
}

func denialRule(hook, message string) string {
	for _, rule := range hookRules {
		inFamily := slices.ContainsFunc(hookFamilies[hook], func(family string) bool {
			return strings.HasPrefix(rule.name, family)
		})
		if inFamily && rule.pattern.MatchString(message) {
			return rule.name
		}
	}
	return hook + ".other"
}
