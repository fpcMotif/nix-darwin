package main

import (
	"bytes"
	"context"
	"fmt"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
)

type lineRange struct {
	start int
	end   int
}

type SpanBlock struct {
	StartLine int    `json:"start_line"`
	EndLine   int    `json:"end_line"`
	Text      string `json:"text"`
}

type SpanFileItem struct {
	Path       string      `json:"path"`
	Exists     bool        `json:"exists"`
	TotalLines int         `json:"total_lines"`
	Language   string      `json:"language"`
	Mode       string      `json:"mode"`
	Outline    string      `json:"outline,omitempty"`
	Blocks     []SpanBlock `json:"blocks,omitempty"`
}

type SpansReport struct {
	Dir          string         `json:"dir"`
	TotalFiles   int            `json:"total_files"`
	TotalMatches int            `json:"total_matches"`
	Truncated    bool           `json:"truncated"`
	OmittedHits  []string       `json:"omitted_hits,omitempty"`
	Items        []SpanFileItem `json:"items"`
}

type spanOptions struct {
	Dir          string
	GrepPattern  string
	ContextLines int
	MaxLinesFull int
	MaxBytes     int
}

var skipWalkDirs = map[string]bool{
	".git":         true,
	".jj":          true,
	"node_modules": true,
	".venv":        true,
	"venv":         true,
	"target":       true,
	"dist":         true,
	"build":        true,
	"result":       true,
	".next":        true,
	".turbo":       true,
	".cache":       true,
	"vendor":       true,
}

func cmdSpans(args []string) (bool, error) {
	var dirStr, grepStr, ctxStr, maxFullStr, maxBytesStr string
	pos, seen, err := parseArgs(args, map[string]*string{
		"--dir":            &dirStr,
		"--grep":           &grepStr,
		"--context":        &ctxStr,
		"--max-lines-full": &maxFullStr,
		"--max-bytes":      &maxBytesStr,
	})
	if err != nil {
		return false, err
	}

	opts := spanOptions{
		Dir:          ".",
		GrepPattern:  grepStr,
		ContextLines: 6,
		MaxLinesFull: 300,
		MaxBytes:     24576,
	}
	if seen["--dir"] && strings.TrimSpace(dirStr) != "" {
		opts.Dir = dirStr
	}
	if seen["--context"] {
		opts.ContextLines, err = parseNonNegInt(ctxStr, "--context")
		if err != nil {
			return false, err
		}
	}
	if seen["--max-lines-full"] {
		opts.MaxLinesFull, err = parsePositiveInt(maxFullStr, "--max-lines-full")
		if err != nil {
			return false, err
		}
	}
	if seen["--max-bytes"] {
		opts.MaxBytes, err = parsePositiveInt(maxBytesStr, "--max-bytes")
		if err != nil {
			return false, err
		}
	}

	if len(pos) == 0 && strings.TrimSpace(opts.GrepPattern) == "" {
		return false, fmt.Errorf("spans requires at least one file/span argument or --grep")
	}

	report, err := RunSpans(context.Background(), pos, opts)
	if err != nil {
		return false, err
	}
	payload, err := fitSpansMaxBytes(&report, opts.MaxBytes)
	if err != nil {
		return false, err
	}
	_, err = os.Stdout.Write(payload)
	return false, err
}

func parseSpanArg(absDir, raw string, ctxLines int) (string, *lineRange, bool) {
	fullCandidate := resolvePath(absDir, raw)
	if pathExists(fullCandidate) {
		return raw, nil, true
	}
	parts := strings.Split(raw, ":")
	if len(parts) >= 3 {
		endNum, errEnd := strconv.Atoi(parts[len(parts)-1])
		startNum, errStart := strconv.Atoi(parts[len(parts)-2])
		if errStart == nil && errEnd == nil && startNum > 0 && endNum >= startNum {
			filePart := strings.Join(parts[:len(parts)-2], ":")
			return filePart, &lineRange{start: startNum, end: endNum}, false
		}
	}
	if len(parts) >= 2 {
		tail := parts[len(parts)-1]
		filePart := strings.Join(parts[:len(parts)-1], ":")
		if dash := strings.IndexByte(tail, '-'); dash > 0 {
			s, err1 := strconv.Atoi(tail[:dash])
			e, err2 := strconv.Atoi(tail[dash+1:])
			if err1 == nil && err2 == nil && s > 0 && e >= s {
				return filePart, &lineRange{start: s, end: e}, false
			}
		}
		if lineNum, errLine := strconv.Atoi(tail); errLine == nil && lineNum > 0 {
			s := lineNum - ctxLines
			if s < 1 {
				s = 1
			}
			return filePart, &lineRange{start: s, end: lineNum + ctxLines}, false
		}
	}
	return raw, nil, false
}

func mergeRanges(ranges []lineRange, maxLine int) []lineRange {
	if len(ranges) == 0 || maxLine <= 0 {
		return nil
	}
	clamped := make([]lineRange, 0, len(ranges))
	for _, r := range ranges {
		s := r.start
		e := r.end
		if s < 1 {
			s = 1
		}
		if e > maxLine {
			e = maxLine
		}
		if s <= e {
			clamped = append(clamped, lineRange{start: s, end: e})
		}
	}
	if len(clamped) == 0 {
		return nil
	}
	sort.Slice(clamped, func(i, j int) bool {
		if clamped[i].start != clamped[j].start {
			return clamped[i].start < clamped[j].start
		}
		return clamped[i].end < clamped[j].end
	})
	merged := []lineRange{clamped[0]}
	for _, cur := range clamped[1:] {
		last := &merged[len(merged)-1]
		if cur.start <= last.end+1 {
			if cur.end > last.end {
				last.end = cur.end
			}
		} else {
			merged = append(merged, cur)
		}
	}
	return merged
}

func formatSpanBlocks(lines []string, ranges []lineRange) []SpanBlock {
	blocks := make([]SpanBlock, 0, len(ranges))
	for _, r := range ranges {
		var sb strings.Builder
		for ln := r.start; ln <= r.end && ln <= len(lines); ln++ {
			if ln > r.start {
				sb.WriteByte('\n')
			}
			sb.WriteString(strconv.Itoa(ln))
			sb.WriteString(": ")
			sb.WriteString(strings.TrimRight(lines[ln-1], "\r"))
		}
		blocks = append(blocks, SpanBlock{
			StartLine: r.start,
			EndLine:   r.end,
			Text:      sb.String(),
		})
	}
	return blocks
}

func splitFileLines(data []byte) []string {
	if len(data) == 0 {
		return nil
	}
	s := string(data)
	s = strings.TrimSuffix(s, "\n")
	return strings.Split(s, "\n")
}

func collectSearchFiles(absDir string, targets []string) ([]string, error) {
	roots := targets
	if len(roots) == 0 {
		roots = []string{absDir}
	}
	var out []string
	seen := make(map[string]struct{})
	for _, t := range roots {
		full := resolvePath(absDir, t)
		info, err := os.Stat(full)
		if err != nil {
			continue
		}
		if !info.IsDir() {
			rel := displayRelPath(absDir, full)
			if _, ok := seen[rel]; !ok {
				seen[rel] = struct{}{}
				out = append(out, rel)
			}
			continue
		}
		err = filepath.WalkDir(full, func(p string, d fs.DirEntry, walkErr error) error {
			if walkErr != nil {
				return nil
			}
			if d.IsDir() {
				if p != full && skipWalkDirs[d.Name()] {
					return filepath.SkipDir
				}
				return nil
			}
			if !d.Type().IsRegular() {
				return nil
			}
			fi, err := d.Info()
			if err != nil || fi.Size() > 2*1024*1024 {
				return nil
			}
			rel := displayRelPath(absDir, p)
			if _, ok := seen[rel]; !ok {
				seen[rel] = struct{}{}
				out = append(out, rel)
			}
			return nil
		})
		if err != nil {
			return nil, err
		}
	}
	sort.Strings(out)
	return out, nil
}

func displayRelPath(absDir, full string) string {
	if rel, err := filepath.Rel(absDir, full); err == nil && !strings.HasPrefix(rel, "..") {
		return filepath.ToSlash(rel)
	}
	return full
}

func RunSpans(ctx context.Context, pos []string, opts spanOptions) (SpansReport, error) {
	absDir, err := filepath.Abs(opts.Dir)
	if err != nil {
		return SpansReport{}, err
	}
	info, err := os.Stat(absDir)
	if err != nil || !info.IsDir() {
		return SpansReport{}, fmt.Errorf("%s is not a directory", absDir)
	}

	var re *regexp.Regexp
	if strings.TrimSpace(opts.GrepPattern) != "" {
		re, err = regexp.Compile(opts.GrepPattern)
		if err != nil {
			return SpansReport{}, fmt.Errorf("invalid --grep regex: %w", err)
		}
	}

	hasCodeDBSnapshot := pathExists(filepath.Join(absDir, "codedb.snapshot"))
	vesaliusBin, _ := exec.LookPath("vesalius")
	codedbBin, _ := exec.LookPath("codedb")

	type fileReq struct {
		path      string
		ranges    []lineRange
		forceFull bool
	}

	var order []string
	reqs := make(map[string]*fileReq)
	var grepScope []string

	for _, arg := range pos {
		filePart, rng, existsAsIs := parseSpanArg(absDir, arg, opts.ContextLines)
		full := resolvePath(absDir, filePart)
		if existsAsIs {
			if st, err := os.Stat(full); err == nil && st.IsDir() && re != nil {
				grepScope = append(grepScope, full)
				continue
			}
		}
		disp := displayRelPath(absDir, full)
		if re != nil && rng == nil {
			grepScope = append(grepScope, full)
			continue
		}
		fr, ok := reqs[disp]
		if !ok {
			fr = &fileReq{path: disp}
			reqs[disp] = fr
			order = append(order, disp)
		}
		if rng != nil {
			fr.ranges = append(fr.ranges, *rng)
		} else {
			fr.forceFull = true
		}
	}

	totalMatches := 0
	var allHits []string

	if re != nil {
		candidates, err := collectSearchFiles(absDir, grepScope)
		if err != nil {
			return SpansReport{}, err
		}
		for _, disp := range candidates {
			full := resolvePath(absDir, disp)
			data, err := os.ReadFile(full)
			if err != nil || bytes.IndexByte(data, 0) >= 0 {
				continue
			}
			lines := splitFileLines(data)
			var hitRanges []lineRange
			for idx, ln := range lines {
				if re.MatchString(ln) {
					lineNo := idx + 1
					totalMatches++
					allHits = append(allHits, fmt.Sprintf("%s:%d", disp, lineNo))
					s := lineNo - opts.ContextLines
					if s < 1 {
						s = 1
					}
					hitRanges = append(hitRanges, lineRange{start: s, end: lineNo + opts.ContextLines})
				}
			}
			if len(hitRanges) == 0 {
				continue
			}
			fr, ok := reqs[disp]
			if !ok {
				fr = &fileReq{path: disp}
				reqs[disp] = fr
				order = append(order, disp)
			}
			fr.ranges = append(fr.ranges, hitRanges...)
		}
	}

	items := make([]SpanFileItem, 0, len(order))
	for _, disp := range order {
		fr := reqs[disp]
		full := resolvePath(absDir, disp)
		lang := detectLanguage(full)
		st, err := os.Stat(full)
		if err != nil || st.IsDir() {
			items = append(items, SpanFileItem{
				Path:     disp,
				Exists:   false,
				Language: lang,
				Mode:     "missing",
			})
			continue
		}
		data, err := os.ReadFile(full)
		if err != nil {
			items = append(items, SpanFileItem{
				Path:     disp,
				Exists:   false,
				Language: lang,
				Mode:     "missing",
			})
			continue
		}
		lines := splitFileLines(data)
		totalLines := len(lines)

		if len(fr.ranges) > 0 && !fr.forceFull {
			merged := mergeRanges(fr.ranges, totalLines)
			items = append(items, SpanFileItem{
				Path:       disp,
				Exists:     true,
				TotalLines: totalLines,
				Language:   lang,
				Mode:       "spans",
				Blocks:     formatSpanBlocks(lines, merged),
			})
			continue
		}

		if totalLines <= opts.MaxLinesFull {
			var blocks []SpanBlock
			if totalLines > 0 {
				blocks = formatSpanBlocks(lines, []lineRange{{start: 1, end: totalLines}})
			}
			items = append(items, SpanFileItem{
				Path:       disp,
				Exists:     true,
				TotalLines: totalLines,
				Language:   lang,
				Mode:       "full",
				Blocks:     blocks,
			})
			continue
		}

		rf := inspectReconFile(ctx, absDir, disp, hasCodeDBSnapshot, vesaliusBin, codedbBin)
		outline := rf.Outline
		if outline == "" {
			outline = scanOutline(data, lang)
		}
		items = append(items, SpanFileItem{
			Path:       disp,
			Exists:     true,
			TotalLines: totalLines,
			Language:   lang,
			Mode:       "outline",
			Outline:    outline,
		})
	}

	return SpansReport{
		Dir:          absDir,
		TotalFiles:   len(items),
		TotalMatches: totalMatches,
		Items:        items,
	}, nil
}

func fitSpansMaxBytes(rep *SpansReport, maxBytes int) ([]byte, error) {
	b, err := encodeCompactJSON(rep)
	if err != nil || len(b) <= maxBytes {
		return b, err
	}
	rep.Truncated = true
	for len(b) > maxBytes && len(rep.Items) > 0 {
		lastIdx := len(rep.Items) - 1
		last := &rep.Items[lastIdx]
		if len(last.Blocks) > 0 {
			blk := last.Blocks[len(last.Blocks)-1]
			if len(rep.OmittedHits) < 64 {
				rep.OmittedHits = append(rep.OmittedHits, fmt.Sprintf("%s:%d-%d", last.Path, blk.StartLine, blk.EndLine))
			}
			last.Blocks = last.Blocks[:len(last.Blocks)-1]
			if len(last.Blocks) == 0 {
				rep.Items = rep.Items[:lastIdx]
			}
		} else if len(last.Outline) > 128 {
			last.Outline = truncateText(last.Outline, len(last.Outline)/2)
		} else {
			if len(rep.OmittedHits) < 64 {
				rep.OmittedHits = append(rep.OmittedHits, last.Path)
			}
			rep.Items = rep.Items[:lastIdx]
		}
		b, err = encodeCompactJSON(rep)
		if err != nil {
			return nil, err
		}
	}
	return b, nil
}
