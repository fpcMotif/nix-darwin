package main

import (
	"bytes"
	"encoding/binary"
	"math/bits"
)

const (
	blankOver = 16
	lowBits   = 0x0101010101010101
	highBits  = 0x8080808080808080
)

type readKeys []string

func (k readKeys) has(key []byte) bool {
	for _, c := range key {
		if c == '\\' || c >= 0x80 {
			return true
		}
	}
	for _, name := range k {
		if len(name) == len(key) && equalFoldASCII(key, name) {
			return true
		}
	}
	return false
}

func equalFoldASCII(key []byte, name string) bool {
	for i, c := range key {
		if 'A' <= c && c <= 'Z' {
			c += 'a' - 'A'
		}
		if c != name[i] {
			return false
		}
	}
	return true
}

type blanker struct {
	keys readKeys
	buf  []byte
}

func (b *blanker) cut(line []byte) []byte {
	if b.keys == nil {
		return line
	}
	out := b.buf[:0]
	copied, at := 0, 0
	var key []byte
	for {
		open := bytes.IndexByte(line[at:], '"')
		if open < 0 {
			break
		}
		open += at
		end := stringEnd(line, open+1)
		if end < 0 {
			return line
		}
		if nextMark(line, end+1) == ':' {
			key = line[open+1 : end]
		} else if end-open > blankOver && !b.keys.has(key) {
			out = append(out, line[copied:open+1]...)
			copied = end
		}
		at = end + 1
	}
	if copied == 0 {
		return line
	}
	out = append(out, line[copied:]...)
	b.buf = out
	return out
}

func stringEnd(line []byte, at int) int {
	for at < len(line) {
		if len(line)-at >= 8 {
			word := binary.LittleEndian.Uint64(line[at:])
			quote := word ^ (lowBits * '"')
			slash := word ^ (lowBits * '\\')
			stop := ((quote-lowBits)&^quote | (slash-lowBits)&^slash | (word-lowBits*0x20)&^word) & highBits
			if stop == 0 {
				at += 8
				continue
			}
			at += bits.TrailingZeros64(stop) >> 3
		}
		switch c := line[at]; {
		case c == '"':
			return at
		case c < 0x20:
			return -1
		case c != '\\':
			at++
		default:
			step := escapeLen(line[at+1:])
			if step == 0 {
				return -1
			}
			at += step
		}
	}
	return -1
}

func escapeLen(rest []byte) int {
	if len(rest) == 0 {
		return 0
	}
	switch rest[0] {
	case '"', '\\', '/', 'b', 'f', 'n', 'r', 't':
		return 2
	case 'u':
		if len(rest) < 5 {
			return 0
		}
		for _, c := range rest[1:5] {
			if !isHex(c) {
				return 0
			}
		}
		return 6
	}
	return 0
}

func isHex(c byte) bool {
	return '0' <= c && c <= '9' || 'a' <= c && c <= 'f' || 'A' <= c && c <= 'F'
}

func nextMark(line []byte, at int) byte {
	for ; at < len(line); at++ {
		switch line[at] {
		case ' ', '\t', '\r', '\n':
		default:
			return line[at]
		}
	}
	return 0
}
