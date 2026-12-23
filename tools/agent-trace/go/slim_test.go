package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

var longText = strings.Repeat("x", 40)

func TestBlankerEmptiesLongStringsNoReaderUses(t *testing.T) {
	keys := readKeys{"type", "name"}
	cases := []struct{ name, line, want string }{
		{"unread key", `{"text":"` + longText + `","type":"user"}`, `{"text":"","type":"user"}`},
		{"read key", `{"type":"` + longText + `"}`, ""},
		{"read key in another case", `{"TYPE":"` + longText + `"}`, ""},
		{"escaped key", `{"\u0074ype":"` + longText + `"}`, ""},
		{"key outside ASCII", `{"ſtyle":"` + longText + `"}`, ""},
		{"short value", `{"text":"short"}`, ""},
		{"array under an unread key", `{"list":["` + longText + `","b"]}`, `{"list":["","b"]}`},
		{"nested objects", `{"a":{"b":"` + longText + `"},"name":"` + longText + `"}`, `{"a":{"b":""},"name":"` + longText + `"}`},
		{"escapes inside the value", `{"text":"` + longText + `\"\\\u00e9` + longText + `"}`, `{"text":""}`},
		{"spaces around the colon", `{"type" : "` + longText + `", "text" : "` + longText + `"}`, `{"type" : "` + longText + `", "text" : ""}`},
		{"value before any key", `["` + longText + `"]`, `[""]`},
		{"control character", "{\"text\":\"" + longText + "\x01\"}", ""},
		{"bad escape", `{"text":"` + longText + `\q"}`, ""},
		{"short unicode escape", `{"text":"` + longText + `\u00"}`, ""},
		{"unterminated string", `{"text":"` + longText, ""},
		{"no strings", `{1:[2,3]}`, ""},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			want := c.want
			if want == "" {
				want = c.line
			}
			long := blanker{keys: keys}
			if got := string(long.cut([]byte(c.line))); got != want {
				t.Fatalf("cut(%s) = %s, want %s", c.line, got, want)
			}
		})
	}
}

func TestBlankerWithoutKeysLeavesLinesAlone(t *testing.T) {
	line := `{"text":"` + longText + `"}`
	var long blanker
	if got := string(long.cut([]byte(line))); got != line {
		t.Fatalf("cut changed the line to %s", got)
	}
}

func statsFacts(line []byte) string {
	record := &Record{}
	if err := json.Unmarshal(line, record); err != nil {
		return "malformed"
	}
	ctx := ParseContext{Path: "s.jsonl", Project: "p"}
	stats := NewStats("")
	stats.AddRecord(record, ctx)
	stats.Finish()
	out, err := json.Marshal(stats)
	if err != nil {
		return err.Error()
	}
	return fmt.Sprintf("%s session=%q call=%q", out, sessionIDFor(record, ctx.Path), record.CallKey())
}

func promptFacts(line []byte) string {
	record := &Record{}
	if err := json.Unmarshal(line, record); err != nil {
		return "malformed"
	}
	human, isHuman := record.HumanPrompt()
	queued, isQueued := record.QueuePrompt()
	return fmt.Sprintf("%q %v %q %v session=%q at=%q", human, isHuman, queued, isQueued, sessionIDFor(record, "s.jsonl"), record.Timestamp)
}

func censusFacts(line []byte) string {
	var row censusRow
	var mismatch *json.UnmarshalTypeError
	if err := json.Unmarshal(line, &row); err != nil && !errors.As(err, &mismatch) {
		return "skipped"
	}
	out, err := json.Marshal(row)
	if err != nil {
		return err.Error()
	}
	return string(out)
}

func blankingSeeds(t testing.TB) [][]byte {
	t.Helper()
	wide := strings.Repeat("w", 300)
	seeds := []string{
		`{"type":"assistant","sessionId":"` + wide + `","requestId":"` + wide + `","uuid":"` + wide + `","timestamp":"2026-12-01T00:00:00Z","message":{"id":"` + wide + `","model":"` + wide + `","usage":{"input_tokens":5,"output_tokens":7},"content":[{"type":"tool_use","name":"` + wide + `","id":"` + wide + `","input":{"command":"` + wide + `","file_path":"` + wide + `","other":"` + wide + `"}},{"type":"text","text":"` + wide + `"},{"type":"thinking","thinking":"` + wide + `","signature":"` + wide + `"}]}}`,
		`{"type":"assistant","requestId":"` + wide + `","message":{"model":"` + wide + `","usage":{"input_tokens":1}},"error":"` + wide + `","apiErrorStatus":"` + wide + `"}`,
		`{"type":"user","sessionId":"s","timestamp":"` + wide + `","cwd":"` + wide + `","message":{"role":"user","content":"` + wide + `"}}`,
		`{"type":"user","isMeta":true,"message":{"content":"` + wide + `"}}`,
		`{"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"` + wide + `","is_error":true,"content":"PreToolUse:Bash hook error: [guard]: ` + wide + `"},{"type":"tool_result","content":[{"type":"text","text":"` + wide + `"}]}]},"toolUseResult":{"is_error":true,"stdout":"` + wide + `"}}`,
		`{"type":"user","toolUseResult":"` + wide + `","message":"` + wide + `"}`,
		`{"type":"queue-operation","operation":"enqueue","content":"` + wide + `","sessionId":"q"}`,
		`{"type":"queue-operation","operation":"` + wide + `","content":["` + wide + `"]}`,
		`{"TYPE":"assistant","Message":{"MODEL":"` + wide + `","ID":"` + wide + `","Content":[{"Type":"tool_use","NAME":"` + wide + `"}]},"SESSIONID":"` + wide + `"}`,
		`{"\u0074ype":"` + wide + `","ſessionId":"` + wide + `","\u006dessage":{"\u006dodel":"` + wide + `"}}`,
		`{"type":"a","type":"` + wide + `","message":null,"message":{"model":"m","model":"` + wide + `"}}`,
		`{"type":5,"sessionId":["` + wide + `"],"message":{"content":[["` + wide + `"],"` + wide + `",{"name":{"name":"` + wide + `"}}]}}`,
		`{"type":"` + wide + `"} trailing`,
		`{"text":"` + wide + `\q","type":"user"}`,
		`{"text":"` + wide + `\ud800","type":"user","name":"\ud800` + wide + `"}`,
		"{\"text\":\"" + wide + "\x01\",\"type\":\"user\"}",
		"{\"text\":\"" + wide + "\xff\",\"type\":\"" + wide + "\xff\"}",
		`{"type":"user","message":{"content":"` + wide,
		`["` + wide + `"]`,
		`"` + wide + `"`,
		`null`,
		`{}`,
		`{`,
		"",
	}
	lines := make([][]byte, 0, len(seeds))
	for _, seed := range seeds {
		lines = append(lines, []byte(seed))
	}
	files, err := filepath.Glob("testdata/hook-census/projects/*/*.jsonl")
	if err != nil {
		t.Fatal(err)
	}
	for _, file := range files {
		data, err := os.ReadFile(file)
		if err != nil {
			t.Fatal(err)
		}
		for _, line := range strings.Split(string(data), "\n") {
			lines = append(lines, []byte(line))
		}
	}
	return lines
}

func FuzzBlankingKeepsWhatEachReaderDecodes(f *testing.F) {
	for _, line := range blankingSeeds(f) {
		f.Add(line)
	}
	readers := []struct {
		name  string
		keys  readKeys
		facts func([]byte) string
	}{
		{"stats", statsKeys, statsFacts},
		{"prompts", promptKeys, promptFacts},
		{"census", censusKeys, censusFacts},
	}
	f.Fuzz(func(t *testing.T, line []byte) {
		for _, reader := range readers {
			long := blanker{keys: reader.keys}
			want := reader.facts(line)
			if got := reader.facts(long.cut(line)); got != want {
				t.Errorf("%s reads %s after blanking, want %s", reader.name, got, want)
			}
		}
	})
}
