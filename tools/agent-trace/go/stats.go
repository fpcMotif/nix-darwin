package main

import (
	"encoding/json"
	"fmt"
	"maps"
	"os"
	"sort"
	"text/tabwriter"
)

type TokenTotals struct {
	Input         int64 `json:"input"`
	Output        int64 `json:"output"`
	CacheRead     int64 `json:"cacheRead"`
	CacheCreation int64 `json:"cacheCreation"`
}

type callUsageKey struct {
	sessionID string
	callID    string
}

type StatsAggregate struct {
	Root             string                   `json:"root"`
	Files            int                      `json:"files"`
	Sessions         int                      `json:"sessions"`
	Calls            int                      `json:"calls"`
	Records          int                      `json:"records"`
	Malformed        int                      `json:"malformed"`
	RecordsByType    map[string]int           `json:"recordsByType"`
	ToolUses         map[string]int           `json:"toolUses"`
	Models           map[string]int           `json:"models"`
	Tokens           TokenTotals              `json:"tokens"`
	APIErrors        int                      `json:"apiErrors"`
	ToolResultErrors int                      `json:"toolResultErrors"`
	Projects         map[string]*ProjectStats `json:"projects"`
	sessions         map[string]struct{}      `json:"-"`
	calls            map[callUsageKey]*TokenTotals
	unkeyedTokens    TokenTotals
	callModels       map[callUsageKey]string
}

type ProjectStats struct {
	Files            int            `json:"files"`
	Sessions         int            `json:"sessions"`
	Calls            int            `json:"calls"`
	Records          int            `json:"records"`
	Malformed        int            `json:"malformed"`
	RecordsByType    map[string]int `json:"recordsByType"`
	APIErrors        int            `json:"apiErrors"`
	ToolResultErrors int            `json:"toolResultErrors"`
	Tokens           TokenTotals    `json:"tokens"`
	sessions         map[string]struct{}
	calls            map[callUsageKey]*TokenTotals
	unkeyedTokens    TokenTotals
}

func NewStats(root string) *StatsAggregate {
	return &StatsAggregate{
		Root:          root,
		RecordsByType: make(map[string]int),
		ToolUses:      make(map[string]int),
		Models:        make(map[string]int),
		Projects:      make(map[string]*ProjectStats),
		sessions:      make(map[string]struct{}),
		calls:         make(map[callUsageKey]*TokenTotals),
		callModels:    make(map[callUsageKey]string),
	}
}

func (s *StatsAggregate) project(name string) *ProjectStats {
	project := s.Projects[name]
	if project == nil {
		project = &ProjectStats{
			RecordsByType: make(map[string]int),
			sessions:      make(map[string]struct{}),
			calls:         make(map[callUsageKey]*TokenTotals),
		}
		s.Projects[name] = project
	}
	return project
}

func RunStats(root, format string) error {
	files, err := ListTranscripts(root)
	if err != nil {
		return err
	}
	stats := NewStats(root)
	if err := parseInOrder(files, fileStats, stats.Merge); err != nil {
		return err
	}
	stats.Finish()
	if format == "json" {
		encoder := json.NewEncoder(os.Stdout)
		encoder.SetIndent("", "  ")
		return encoder.Encode(stats)
	}
	return stats.PrintTable()
}

var statsKeys = readKeys{"type", "sessionid", "requestid", "id", "model", "name"}

func fileStats(file Transcript) (*StatsAggregate, error) {
	stats := NewStats("")
	project := stats.project(file.Project)
	parsed, err := ParseFile(file.Path, file.Project, statsKeys, func(record *Record, ctx ParseContext) error {
		stats.AddRecord(record, ctx)
		return nil
	})
	stats.Files, project.Files = 1, 1
	stats.Malformed, project.Malformed = parsed.Malformed, parsed.Malformed
	return stats, err
}

func (s *StatsAggregate) Merge(later *StatsAggregate) {
	s.Files += later.Files
	s.Records += later.Records
	s.Malformed += later.Malformed
	s.APIErrors += later.APIErrors
	s.ToolResultErrors += later.ToolResultErrors
	addCounts(s.RecordsByType, later.RecordsByType)
	addCounts(s.ToolUses, later.ToolUses)
	addCounts(s.Models, later.Models)
	maps.Copy(s.sessions, later.sessions)
	mergeCalls(s.calls, later.calls)
	s.unkeyedTokens.add(later.unkeyedTokens)
	for key, model := range later.callModels {
		if _, seen := s.callModels[key]; !seen {
			s.callModels[key] = model
		}
	}
	for name, project := range later.Projects {
		s.project(name).merge(project)
	}
}

func (p *ProjectStats) merge(later *ProjectStats) {
	p.Files += later.Files
	p.Records += later.Records
	p.Malformed += later.Malformed
	p.APIErrors += later.APIErrors
	p.ToolResultErrors += later.ToolResultErrors
	addCounts(p.RecordsByType, later.RecordsByType)
	maps.Copy(p.sessions, later.sessions)
	mergeCalls(p.calls, later.calls)
	p.unkeyedTokens.add(later.unkeyedTokens)
}

func addCounts(counts, more map[string]int) {
	for key, value := range more {
		counts[key] += value
	}
}

func mergeCalls(calls, later map[callUsageKey]*TokenTotals) {
	for key, tokens := range later {
		if entry := calls[key]; entry != nil {
			entry.raise(*tokens)
		} else {
			calls[key] = tokens
		}
	}
}

func (s *StatsAggregate) AddRecord(record *Record, ctx ParseContext) {
	projectStats := s.project(ctx.Project)
	s.Records++
	projectStats.Records++

	sessionID := sessionIDFor(record, ctx.Path)
	s.sessions[sessionID] = struct{}{}
	projectStats.sessions[sessionID] = struct{}{}

	recordType := bucketRecordType(record.Type)
	s.RecordsByType[recordType]++
	projectStats.RecordsByType[recordType]++

	if record.Type == "assistant" && record.Message != nil {
		callKey := record.CallKey()
		if record.Message.Model != "" {
			if callKey == "" {
				s.Models[record.Message.Model]++
			} else {
				mk := callUsageKey{sessionID: sessionID, callID: callKey}
				if _, seen := s.callModels[mk]; !seen {
					s.callModels[mk] = record.Message.Model
				}
			}
		}
		recordUsage(s.calls, &s.unkeyedTokens, sessionID, callKey, record.Message.Usage)
		recordUsage(projectStats.calls, &projectStats.unkeyedTokens, sessionID, callKey, record.Message.Usage)
	}
	for _, name := range record.ToolUseNames() {
		s.ToolUses[name]++
	}
	if record.HasAPIError() {
		s.APIErrors++
		projectStats.APIErrors++
	}
	if record.HasToolError() {
		s.ToolResultErrors++
		projectStats.ToolResultErrors++
	}
}

func (s *StatsAggregate) Finish() {
	s.Sessions = len(s.sessions)
	s.Calls = len(s.calls)
	s.Tokens = sumTokens(s.unkeyedTokens, s.calls)
	for _, model := range s.callModels {
		s.Models[model]++
	}
	for _, project := range s.Projects {
		project.Sessions = len(project.sessions)
		project.Calls = len(project.calls)
		project.Tokens = sumTokens(project.unkeyedTokens, project.calls)
	}
}

func recordUsage(calls map[callUsageKey]*TokenTotals, unkeyed *TokenTotals, sessionID, callID string, usage *Usage) {
	if usage == nil {
		return
	}
	if callID == "" {
		unkeyed.add(usage.totals())
		return
	}
	key := callUsageKey{sessionID: sessionID, callID: callID}
	entry := calls[key]
	if entry == nil {
		entry = &TokenTotals{}
		calls[key] = entry
	}
	entry.raise(usage.totals())
}

func (u *Usage) totals() TokenTotals {
	return TokenTotals{
		Input:         u.InputTokens,
		Output:        u.OutputTokens,
		CacheRead:     u.CacheReadInputTokens,
		CacheCreation: u.CacheCreationInputTokens,
	}
}

func (t *TokenTotals) raise(other TokenTotals) {
	t.Input = max(t.Input, other.Input)
	t.Output = max(t.Output, other.Output)
	t.CacheRead = max(t.CacheRead, other.CacheRead)
	t.CacheCreation = max(t.CacheCreation, other.CacheCreation)
}

func (t *TokenTotals) add(other TokenTotals) {
	t.Input += other.Input
	t.Output += other.Output
	t.CacheRead += other.CacheRead
	t.CacheCreation += other.CacheCreation
}

func sumTokens(base TokenTotals, calls map[callUsageKey]*TokenTotals) TokenTotals {
	total := base
	for _, entry := range calls {
		total.add(*entry)
	}
	return total
}

func (s *StatsAggregate) PrintTable() error {
	writer := tabwriter.NewWriter(os.Stdout, 0, 0, 2, ' ', 0)
	fmt.Fprintf(writer, "Root:\t%s\n", s.Root)
	fmt.Fprintf(writer, "Files:\t%d\n", s.Files)
	fmt.Fprintf(writer, "Sessions:\t%d\n", s.Sessions)
	fmt.Fprintf(writer, "Calls:\t%d\n", s.Calls)
	fmt.Fprintf(writer, "Records:\t%d\n", s.Records)
	fmt.Fprintf(writer, "Malformed:\t%d\n", s.Malformed)
	fmt.Fprintf(writer, "API errors:\t%d\n", s.APIErrors)
	fmt.Fprintf(writer, "Tool result errors:\t%d\n", s.ToolResultErrors)
	fmt.Fprintf(writer, "Tokens:\tinput=%d output=%d cache-read=%d cache-creation=%d\n", s.Tokens.Input, s.Tokens.Output, s.Tokens.CacheRead, s.Tokens.CacheCreation)

	fmt.Fprintln(writer, "\nRecords by type")
	fmt.Fprintln(writer, "TYPE\tCOUNT")
	for _, item := range sortedCounts(s.RecordsByType) {
		fmt.Fprintf(writer, "%s\t%d\n", item.Key, item.Value)
	}

	fmt.Fprintln(writer, "\nTool use histogram")
	fmt.Fprintln(writer, "TOOL\tCOUNT")
	for _, item := range sortedCounts(s.ToolUses) {
		fmt.Fprintf(writer, "%s\t%d\n", item.Key, item.Value)
	}

	fmt.Fprintln(writer, "\nModels")
	fmt.Fprintln(writer, "MODEL\tCOUNT")
	for _, item := range sortedCounts(s.Models) {
		fmt.Fprintf(writer, "%s\t%d\n", item.Key, item.Value)
	}

	fmt.Fprintln(writer, "\nProjects")
	fmt.Fprintln(writer, "PROJECT\tFILES\tSESSIONS\tRECORDS\tMALFORMED\tAPI_ERRORS\tTOOL_ERRORS\tINPUT\tOUTPUT")
	projectNames := make([]string, 0, len(s.Projects))
	for name := range s.Projects {
		projectNames = append(projectNames, name)
	}
	sort.Strings(projectNames)
	for _, name := range projectNames {
		project := s.Projects[name]
		fmt.Fprintf(writer, "%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", name, project.Files, project.Sessions, project.Records, project.Malformed, project.APIErrors, project.ToolResultErrors, project.Tokens.Input, project.Tokens.Output)
	}
	return writer.Flush()
}

type countItem struct {
	Key   string
	Value int
}

func sortedCounts(counts map[string]int) []countItem {
	items := make([]countItem, 0, len(counts))
	for key, value := range counts {
		items = append(items, countItem{Key: key, Value: value})
	}
	sort.Slice(items, func(i, j int) bool {
		if items[i].Value == items[j].Value {
			return items[i].Key < items[j].Key
		}
		return items[i].Value > items[j].Value
	})
	return items
}
