package main

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
)

type repoResolver struct {
	home        string
	defaultRoot string
}

func newRepoResolver() repoResolver {
	home, _ := os.UserHomeDir()
	r := repoResolver{home: home}
	if cwd, err := os.Getwd(); err == nil {
		r.defaultRoot = r.rootOf(cwd)
	}
	return r
}

func (r repoResolver) resolve(repo string, candidates ...string) (string, error) {
	start := strings.TrimSpace(repo)
	if start != "" {
		if !filepath.IsAbs(start) {
			return "", r.missingRepo()
		}
		if info, err := os.Stat(start); err != nil || !info.IsDir() {
			return "", fmt.Errorf("repo %q is not a directory", start)
		}
	} else {
		for _, candidate := range candidates {
			if filepath.IsAbs(candidate) {
				start = candidate
				break
			}
		}
	}
	if start == "" {
		if r.defaultRoot != "" {
			return r.defaultRoot, nil
		}
		return "", r.missingRepo()
	}
	if root := r.rootOf(start); root != "" {
		return root, nil
	}
	return "", fmt.Errorf("%q is not inside a Git or JJ checkout; pass repo as the absolute checkout root, or search that folder with bgrep", start)
}

func (r repoResolver) missingRepo() error {
	return fmt.Errorf("pass repo as the absolute checkout root, for example repo=%s", filepath.Join(r.home, "devv", "PROJECT"))
}

func (r repoResolver) rootOf(path string) string {
	for dir := filepath.Clean(path); !isBroadDir(r.home, dir); dir = filepath.Dir(dir) {
		if pathExists(filepath.Join(dir, ".git")) || pathExists(filepath.Join(dir, ".jj")) {
			return dir
		}
	}
	return ""
}

func isBroadDir(home, dir string) bool {
	if dir == "" || dir == "." || dir == string(filepath.Separator) {
		return true
	}
	return home != "" && (dir == home || strings.HasPrefix(home, dir+string(filepath.Separator)))
}
