package main

import (
	"bytes"
	"encoding/json"
	"slices"
)

type ordered[V any] struct {
	keys   []string
	values map[string]V
}

func (o *ordered[V]) set(key string, value V) {
	if o.values == nil {
		o.values = make(map[string]V)
	}
	if _, seen := o.values[key]; !seen {
		o.keys = append(o.keys, key)
	}
	o.values[key] = value
}

func (o ordered[V]) MarshalJSON() ([]byte, error) {
	var out bytes.Buffer
	encoder := json.NewEncoder(&out)
	encoder.SetEscapeHTML(false)
	out.WriteByte('{')
	for i, key := range o.keys {
		if i > 0 {
			out.WriteByte(',')
		}
		if err := encoder.Encode(key); err != nil {
			return nil, err
		}
		out.WriteByte(':')
		if err := encoder.Encode(o.values[key]); err != nil {
			return nil, err
		}
	}
	out.WriteByte('}')
	return out.Bytes(), nil
}

type tally struct{ ordered[int] }

func (t *tally) add(key string, n int) {
	t.set(key, t.values[key]+n)
}

func (t *tally) merge(later tally) {
	for _, key := range later.keys {
		t.add(key, later.values[key])
	}
}

func (t tally) total() int {
	sum := 0
	for _, n := range t.values {
		sum += n
	}
	return sum
}

func (t tally) mostCommon(limit int) tally {
	keys := slices.Clone(t.keys)
	slices.SortStableFunc(keys, func(a, b string) int { return t.values[b] - t.values[a] })
	return tally{ordered[int]{keys: keys[:min(limit, len(keys))], values: t.values}}
}
