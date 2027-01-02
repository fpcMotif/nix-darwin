#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#include <regex.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "hooklib.h"

static void jwrite_obj_with_command(Buf *b, const JVal *obj, const char *cmd) {
  buf_putc(b, '{');
  bool wrote_cmd = false;
  bool first = true;
  if (obj && obj->type == J_OBJ) {
    for (size_t i = 0; i < obj->u.obj.len; i++) {
      const char *k = obj->u.obj.entries[i].key;
      if (!first) buf_putc(b, ',');
      first = false;
      jwrite_str(b, k);
      buf_putc(b, ':');
      if (strcmp(k, "command") == 0) {
        jwrite_str(b, cmd);
        wrote_cmd = true;
      } else {
        jwrite_val(b, obj->u.obj.entries[i].val);
      }
    }
  }
  if (!wrote_cmd) {
    if (!first) buf_putc(b, ',');
    jwrite_str(b, "command");
    buf_putc(b, ':');
    jwrite_str(b, cmd);
  }
  buf_putc(b, '}');
}

static bool re_match_line(const char *text, const char *pattern, int cflags) {
  regex_t re;
  if (regcomp(&re, pattern, REG_EXTENDED | REG_NOSUB | cflags) != 0) return false;
  bool hit = false;
  const char *p = text;
  char stack[1024];
  for (;;) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    char *line = stack;
    if (len < sizeof(stack)) {
      if (len) memcpy(stack, p, len);
      stack[len] = '\0';
    } else {
      line = xstrdup_n(p, len);
    }
    if (regexec(&re, line, 0, NULL, 0) == 0) {
      if (line != stack) free(line);
      hit = true;
      break;
    }
    if (line != stack) free(line);
    if (!nl) break;
    p = nl + 1;
  }
  regfree(&re);
  return hit;
}


#define SPACES " \t\n\v\f\r"

static const char *base_name(const char *p) {
  const char *s = strrchr(p, '/');
  return s ? s + 1 : p;
}

static const char *skip_space(const char *p) {
  while (isspace((unsigned char)*p)) p++;
  return p;
}

static bool is_blank_char(char c) {
  return c != '\n' && isspace((unsigned char)c);
}

static size_t name_len(const char *s) {
  if (!isalpha((unsigned char)*s) && *s != '_') return 0;
  size_t n = 1;
  while (isalnum((unsigned char)s[n]) || s[n] == '_') n++;
  return n;
}

static bool is_assignment(const char *s) {
  size_t n = name_len(s);
  return n > 0 && s[n] == '=';
}

static bool has_word(const char *s, const char *word, const char *lead) {
  size_t n = strlen(word);
  for (const char *p = strstr(s, word); p; p = strstr(p + 1, word)) {
    if (p > s && !isspace((unsigned char)p[-1]) && !strchr(lead, p[-1])) continue;
    if (!p[n] || isspace((unsigned char)p[n])) return true;
  }
  return false;
}

static bool has_pair(const char *s, const char *word, const char *next) {
  size_t n = strlen(word);
  for (const char *p = strstr(s, word); p; p = strstr(p + 1, word)) {
    const char *q = skip_space(p + n);
    if (q > p + n && strncmp(q, next, strlen(next)) == 0) return true;
  }
  return false;
}

static bool find_cmd_word(const char *cmd, size_t from, const char *word, size_t *at) {
  size_t n = strlen(word);
  for (const char *p = strstr(cmd + from, word); p; p = strstr(p + 1, word)) {
    if (p[n] && !isspace((unsigned char)p[n])) continue;
    const char *lead = p;
    while (lead > cmd + from && isspace((unsigned char)lead[-1])) lead--;
    if (p == cmd || (lead > cmd + from && strchr(";&|", lead[-1]))) {
      *at = (size_t)(p - cmd);
      return true;
    }
  }
  return false;
}

static char *str_replace_all(const char *src, const char *needle, const char *repl) {
  size_t nlen = strlen(needle);
  size_t rlen = strlen(repl);
  if (nlen == 0) return xstrdup(src);
  Buf b;
  buf_init(&b);
  const char *p = src;
  for (;;) {
    const char *hit = strstr(p, needle);
    if (!hit) {
      buf_put(&b, p);
      break;
    }
    buf_put_n(&b, p, (size_t)(hit - p));
    buf_put_n(&b, repl, rlen);
    p = hit + nlen;
  }
  return buf_take(&b);
}

static long count_file_lines(const char *path) {
  struct stat st;
  if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
  int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;
  char buf[32768];
  long lines = 0;
  for (ssize_t n; (n = read(fd, buf, sizeof(buf))) > 0;) {
    for (ssize_t i = 0; i < n; i++) lines += buf[i] == '\n';
  }
  close(fd);
  return lines;
}

static long parse_max_lines(void) {
  const char *v = getenv("READ_GUARD_MAX_LINES");
  if (!v || !v[0]) return 300;
  char *end = NULL;
  long n = strtol(v, &end, 10);
  if (!end || *end != '\0' || n <= 0) return 300;
  return n;
}

static long long parse_max_read_bytes(void) {
  const char *v = getenv("READ_GUARD_MAX_BYTES");
  if (!v || !v[0]) return 5242880LL;
  char *end = NULL;
  long long n = strtol(v, &end, 10);
  if (!end || *end != '\0' || n <= 0) return 5242880LL;
  return n;
}

static bool check_oversized_read(const char *path, bool code_mode, bool agy, Buf *reason_out) {
  if (env_nonempty("SEARCH_GUARD_OFF") || !path || !path[0]) return false;
  struct stat st;
  if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
  long long max_bytes = parse_max_read_bytes();
  if ((long long)st.st_size <= max_bytes) return false;
  double size_mb = (double)st.st_size / (1024.0 * 1024.0);
  double limit_mb = (double)max_bytes / (1024.0 * 1024.0);
  if (agy) {
    buf_printf(reason_out,
               "File is %.1f MB (limit %.1f MB). Pass StartLine/EndLine or ByteOffset, or query in run_command with jq, bun -e, or bgrep.",
               size_mb, limit_mb);
  } else if (code_mode) {
    buf_printf(reason_out,
               "File is %.1f MB (limit %.1f MB). Use file(path).slice(offset, limit) or query in Bash with jq, bun -e, or bgrep.",
               size_mb, limit_mb);
  } else {
    buf_printf(reason_out,
               "File is %.1f MB (limit %.1f MB). Pass offset/limit to Read or query in Bash with jq, bun -e, or bgrep.",
               size_mb, limit_mb);
  }
  return true;
}

static const char *nested_dir = NULL;

static char *get_cwd_fallback(const JVal *root) {
  if (nested_dir) return xstrdup(nested_dir);
  const char *cwd = jobj_str(root, "cwd");
  if (cwd && cwd[0]) return xstrdup(cwd);
  char buf[PATH_MAX];
  if (getcwd(buf, sizeof(buf))) return xstrdup(buf);
  return xstrdup(".");
}

static int run_shell_routing(const JVal *root, bool codex_mode) {
  bool subagent = false;
  if (root) {
    const char *src = jobj_str(root, "source");
    if (src && strcmp(src, "resume") == 0) return 0;
    const char *evt = jobj_str(root, "hook_event_name");
    subagent = evt && strcmp(evt, "SubagentStart") == 0;
    const char *agent = jobj_str(root, "agent_type");
    if (subagent && agent && (strcmp(agent, "web-fetch") == 0 || strcmp(agent, "statusline-setup") == 0)) return 0;
  }
  const char *route = codex_mode
      ? "apply_patch for file edits (scratchpad writes allowed); uv run for Python, bun for JS scripts; "
        "jj/jj pr in jj repos; Search or bat -pp -r A:B for reads (avoid bare cat on files). "
        "Bash starts in the session directory: write each command bare, with relative paths. "
        "Use bdu -d 1 DIR for disk usage. shell-guard "
        "rewrites cat->bat -pp (long files are denied), cd->z, grep -r->bgrep, curl->ax, curl | sh->ax | bashka, cp->fcp, sed -n->bat, rg->bgrep, fd->bfd, find DIR -name PAT->bfd, ls/eza/lsd->blsd, "
        "zsh PIPESTATUS, and plain git init and git worktree add (quoted paths or extra flags are denied: "
        "run jj git init --colocate or jj workspace add). It denies sed -i (use apply_patch)."
      : "Edit/Write for file edits (scratchpad writes allowed); uv run for Python, bun for JS scripts; "
        "jj/jj pr in jj repos; Search or bat -pp -r A:B for long reads. "
        "Type these directly: 'bgrep -n PAT DIR' to search (skips ignored files), 'bfd -g GLOB DIR' to find files, "
        "'blsd -la DIR' or 'blsd --tree --depth 2 --gitignore DIR' to list (keep eza for -D/-f/-@/-O/--git-repos/--short-nix), 'fcp SRC DST' to copy files or folders (no flags), 'z DIR' to change directory. "
        "Bash starts in the session directory: write each command bare, with relative paths. "
        "shell-guard rewrites and runs curl->ax, curl | sh->ax | bashka, sed -n->bat, du -sh->bdu -sh, "
        "zsh PIPESTATUS, and plain git init and git worktree add (quoted paths or extra "
        "flags are denied: run jj git init --colocate or jj workspace add). "
        "It denies sed -i (use Edit). For other du forms (use bdu -d 1 DIR), curl, node, python, git grep, and read-only git in jj repos it runs the command "
        "and names the preferred one: type that one next time.";
  Buf msg, out;
  buf_init(&msg);
  buf_init(&out);
  buf_put(&msg, "Shell routes (override Bash): ");
  buf_put(&msg, route);
  if (!codex_mode && env_nonempty("CLAUDE_CODE_EXPERIMENTAL_CODE_MODE")) {
    buf_put(&msg,
            " In REPL scripts the same routes hold, and a command string runs with $(CMD), since sh -c hides "
            "it from review: run in another directory with tool flags ('jj -R DIR', 'git -C DIR', 'bun --cwd DIR', 'make -C DIR') or a subshell $`(z ${DIR} && CMD)` (never .cwd(), cd, or bare top-level z, which drift the shell and emit legacy cd), read with file(PATH).slice(A, N) or file(PATH).text(), "
            "change with edit(PATH, [[old, next]]) or write(PATH, text), outline >300-line files first with "
            "'vesalius outline FILE --repo REPO' (TS/Swift) or 'codedb REPO outline FILE', trace symbols with "
            "'codedb REPO explain|callpath|context --local' or 'vesalius usages TARGET --repo REPO', and locate "
            "inside the session checkout with tools.mcp__fff__grep({query, path, definitions_only}), "
            "tools.mcp__fff__multi_grep({patterns, constraints}), or tools.mcp__fff__find_files({query, path}) "
            "(fff takes no repo argument; search other repos with 'bgrep PAT DIR'); shell-guard rewrites 'cat FILE' to bat -pp there and denies long files.");
  }
  if (subagent) {
    buf_put(&msg,
            codex_mode
                ? " It also denies writing files from Bash (heredoc, echo/printf redirect, inline script, "
                  "sed -i, perl -i, sd), cat on a file, du, and foreground sleep-poll loops: create/change "
                  "with apply_patch, read with bat -pp, and batch independent calls in one message. "
                  "Search with 'bgrep -n PAT DIR' and never 'grep -r'; pass absolute paths instead of cd."
                : " It also denies writing files from Bash (heredoc, echo/printf redirect, inline script, "
                  "sed -i, perl -i, sd), cat on a file, and foreground sleep-poll loops: create with Write, "
                  "change with Edit, read with Read, and batch independent calls in one message. "
                  "Search with 'bgrep -n PAT DIR' and never 'grep -r'; pass absolute paths instead of cd.");
  }
  buf_put(&out, "{\"hookSpecificOutput\":{\"hookEventName\":");
  jwrite_str(&out, subagent ? "SubagentStart" : "SessionStart");
  buf_put(&out, ",\"additionalContext\":");
  jwrite_str(&out, msg.data);
  buf_put(&out, "}}\n");
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&msg);
  buf_free(&out);
  return 0;
}

static int run_browser_file_guard(const JVal *root) {
  if (env_nonempty("BROWSER_FILE_GUARD_OFF") || !root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  if (!ti || ti->type != J_OBJ) return 0;
  bool bad = false;
  const char *url = jobj_str(ti, "url");
  if (url && re_match_line(url, "^file:", REG_ICASE)) bad = true;
  if (!bad) {
    const JVal *acts = jobj_get(ti, "actions");
    if (acts && acts->type == J_ARR) {
      for (size_t i = 0; i < acts->u.arr.len; i++) {
        const JVal *inp = jobj_get(acts->u.arr.items[i], "input");
        const char *u = jobj_str(inp, "url");
        if (u && re_match_line(u, "^file:", REG_ICASE)) {
          bad = true;
          break;
        }
      }
    }
  }
  if (bad) {
    claude_deny("file:// denied in the browser pane. Use Artifact or SendUserFile to show HTML, agent-browser to check it.");
  }
  return 0;
}

static int run_context_handoff(const JVal *root, const char *mode) {
  if (!root || !mode || strcmp(mode, "resume") != 0) return 0;
  const char *src = jobj_str(root, "source");
  if (!src || strcmp(src, "compact") != 0) return 0;
  const char *transcript = jobj_str(root, "transcript_path");
  struct stat st;
  if (!transcript || !transcript[0] || stat(transcript, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
  Buf ctx, out;
  buf_init(&ctx);
  buf_init(&out);
  buf_printf(
      &ctx,
      "Compaction summarized earlier turns; the full JSONL transcript remains at %s if you need an exact prior string or decision.",
      transcript);
  buf_put(&out, "{\"hookSpecificOutput\":{\"hookEventName\":\"SessionStart\",\"additionalContext\":");
  jwrite_str(&out, ctx.data);
  buf_put(&out, "}}\n");
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&ctx);
  buf_free(&out);
  return 0;
}

static bool has_agy_read_ext(const char *path) {
  static const char *const exts[] = {
    ".zig", ".rs", ".go", ".ts", ".tsx", ".js", ".jsx", ".mjs", ".cjs",
    ".py", ".swift", ".c", ".h", ".cc", ".cpp", ".hpp", ".java", ".kt", ".sh"
  };
  size_t plen = strlen(path);
  for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
    size_t elen = strlen(exts[i]);
    if (plen >= elen && strcmp(path + plen - elen, exts[i]) == 0) return true;
  }
  return false;
}

static bool has_subpath_arg(const char *s) {
  return re_match_line(s, "(^|[[:space:]])[^-[:space:]][^[:space:]]*/", 0);
}

typedef struct {
  char **items;
  size_t len;
  size_t cap;
} StrList;

static void strlist_init(StrList *l) {
  l->items = NULL;
  l->len = 0;
  l->cap = 0;
}

static void strlist_free(StrList *l) {
  for (size_t i = 0; i < l->len; i++) free(l->items[i]);
  free(l->items);
  l->items = NULL;
  l->len = 0;
  l->cap = 0;
}

static void strlist_push(StrList *l, char *s) {
  if (l->len == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 8;
    l->items = xrealloc(l->items, l->cap * sizeof(char *));
  }
  l->items[l->len++] = s;
}

static void strlist_push_unique(StrList *l, const char *s) {
  for (size_t i = 0; i < l->len; i++) {
    if (strcmp(l->items[i], s) == 0) return;
  }
  strlist_push(l, xstrdup(s));
}

static char *strip_heredocs(const char *cmd);
static bool span_in(const char *s, size_t len, const char *const *set);
static char *resolve_dir(const char *base, const char *raw_path);
static bool split_tokens_q(const char *s, size_t len, StrList *raws, StrList *vals);
static size_t segment_end(const char *cmd, size_t start);
static bool str_in(const char *s, const char *const *set);

static bool is_code_mode_call(const JVal *root) {
  const char *id = root ? jobj_str(root, "tool_use_id") : NULL;
  return id && strncmp(id, "repl_", 5) == 0;
}

static char *expand_shell_path(const char *cur_dir, const char *val, const char *home) {
  Buf b;
  buf_init(&b);
  const char *h = home ? home : "";
  if (strcmp(val, "~") == 0) {
    buf_put(&b, h);
  } else if (strncmp(val, "~/", 2) == 0) {
    buf_printf(&b, "%s/%s", h, val + 2);
  } else if (strcmp(val, "$HOME") == 0 || strcmp(val, "${HOME}") == 0) {
    buf_put(&b, h);
  } else if (strncmp(val, "$HOME/", 6) == 0) {
    buf_printf(&b, "%s/%s", h, val + 6);
  } else if (strncmp(val, "${HOME}/", 8) == 0) {
    buf_printf(&b, "%s/%s", h, val + 8);
  } else if (val[0] == '/') {
    buf_put(&b, val);
  } else {
    buf_printf(&b, "%s/%s", (cur_dir && cur_dir[0]) ? cur_dir : ".", val);
  }
  return buf_take(&b);
}

static bool raw_has_dynamic_expansion(const char *raw) {
  bool in_sq = false;
  bool in_dq = false;
  for (size_t i = 0; raw[i]; i++) {
    char c = raw[i];
    if (in_sq) {
      if (c == '\'') in_sq = false;
      continue;
    }
    if (c == '\\' && raw[i + 1]) {
      i++;
      continue;
    }
    if (c == '"' && !in_sq) {
      in_dq = !in_dq;
      continue;
    }
    if (!in_dq && c == '\'') {
      in_sq = true;
      continue;
    }
    if (c == '`') return true;
    if (!in_dq && c == ')') return true;
    if (c == '$') {
      if (strncmp(raw + i, "$HOME", 5) == 0 &&
          (raw[i + 5] == '/' || raw[i + 5] == '\0' || raw[i + 5] == '"')) {
        i += 4;
        continue;
      }
      if (strncmp(raw + i, "${HOME}", 7) == 0 &&
          (raw[i + 7] == '/' || raw[i + 7] == '\0' || raw[i + 7] == '"')) {
        i += 6;
        continue;
      }
      return true;
    }
  }
  return false;
}

static bool seg_has_unquoted_redir(const char *s, size_t len) {
  bool in_sq = false;
  bool in_dq = false;
  for (size_t i = 0; i < len; i++) {
    char c = s[i];
    if (in_sq) {
      if (c == '\'') in_sq = false;
      continue;
    }
    if (c == '\\' && i + 1 < len) {
      i++;
      continue;
    }
    if (c == '"') {
      in_dq = !in_dq;
      continue;
    }
    if (!in_dq && c == '\'') {
      in_sq = true;
      continue;
    }
    if (!in_dq && (c == '<' || c == '>')) return true;
  }
  return false;
}

static size_t skip_cmd_wrappers(const StrList *vals) {
  static const char *const wraps[] = { "sudo", "time", "nohup", "exec", "command", "env", NULL };
  size_t i = 0;
  while (i < vals->len) {
    const char *v = vals->items[i];
    if (is_assignment(v) || str_in(v, wraps)) {
      i++;
    } else {
      break;
    }
  }
  return i;
}

static bool is_bat_valued_flag(const char *v) {
  static const char *const flags[] = {
    "-l", "--language", "--theme", "--pager", "--paging",
    "--decorations", "--color", "--wrap", "--tabs",
    "-H", "--highlight-line", "--map-syntax", "-m", NULL
  };
  return str_in(v, flags);
}

static bool seg_pipes_to_filter(const char *s, size_t seg_end, bool *is_pipe_out) {
  static const char *const filters[] = {
    "head", "tail", "rg", "bgrep", "grep", "egrep", "fgrep",
    "wc", "jq", "bjq", "cut", "awk", "bawk", "sort", "uniq", NULL
  };
  size_t k = seg_end;
  while (s[k] == ' ' || s[k] == '\t' || s[k] == ')') k++;
  if (s[k] != '|' || s[k + 1] == '|') {
    *is_pipe_out = false;
    return false;
  }
  *is_pipe_out = true;
  k++;
  while (s[k] == ' ' || s[k] == '\t' || s[k] == '(') k++;
  size_t d_end = segment_end(s, k);
  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  bool ok = false;
  if (split_tokens_q(s + k, d_end - k, &raws, &vals)) {
    size_t idx = skip_cmd_wrappers(&vals);
    if (idx < vals.len && str_in(vals.items[idx], filters)) ok = true;
  }
  strlist_free(&raws);
  strlist_free(&vals);
  return ok;
}

static char *normalize_lex_path(const char *p) {
  if (!p || !p[0]) return xstrdup("");
  bool abs = (p[0] == '/');
  StrList parts;
  strlist_init(&parts);
  const char *cur = p;
  while (*cur) {
    while (*cur == '/') cur++;
    if (!*cur) break;
    const char *end = cur;
    while (*end && *end != '/') end++;
    size_t plen = (size_t)(end - cur);
    if (plen == 1 && cur[0] == '.') {
    } else if (plen == 2 && cur[0] == '.' && cur[1] == '.') {
      if (parts.len > 0 && strcmp(parts.items[parts.len - 1], "..") != 0) {
        free(parts.items[--parts.len]);
      } else if (!abs) {
        strlist_push(&parts, xstrdup(".."));
      }
    } else {
      strlist_push(&parts, xstrdup_n(cur, plen));
    }
    cur = end;
  }
  Buf b;
  buf_init(&b);
  if (abs) buf_putc(&b, '/');
  for (size_t i = 0; i < parts.len; i++) {
    if (i > 0) buf_putc(&b, '/');
    buf_put(&b, parts.items[i]);
  }
  if (b.len == 0) buf_put(&b, abs ? "/" : ".");
  strlist_free(&parts);
  return buf_take(&b);
}

static bool is_protected_read_path(const char *expanded_path, const char *home) {
  char *norm = normalize_lex_path(expanded_path);
  const char *slash = strrchr(norm, '/');
  const char *base = slash ? slash + 1 : norm;
  bool hit = false;
  if (strcasecmp(base, ".env") == 0) {
    hit = true;
  } else if (strncasecmp(base, ".env.", 5) == 0) {
    const char *kind = base + 5;
    if (strcmp(kind, "schema") != 0 && strcmp(kind, "example") != 0 &&
        strcmp(kind, "sample") != 0 && strcmp(kind, "template") != 0 &&
        strcmp(kind, "dist") != 0 && strcmp(kind, "defaults") != 0) {
      hit = true;
    }
  } else {
    size_t blen = strlen(base);
    if (blen >= 4 && strcasecmp(base + blen - 4, ".pem") == 0) hit = true;
  }
  if (!hit && home && home[0]) {
    char *nhome = normalize_lex_path(home);
    size_t hlen = strlen(nhome);
    while (hlen > 1 && nhome[hlen - 1] == '/') nhome[--hlen] = '\0';
    if (hlen > 0 && strncasecmp(norm, nhome, hlen) == 0 && norm[hlen] == '/') {
      const char *rel = norm + hlen + 1;
      if (strcasecmp(rel, ".ssh") == 0 || strncasecmp(rel, ".ssh/", 5) == 0 ||
          strcasecmp(rel, ".aws") == 0 || strncasecmp(rel, ".aws/", 5) == 0 ||
          strcasecmp(rel, ".gnupg") == 0 || strncasecmp(rel, ".gnupg/", 7) == 0 ||
          strcasecmp(rel, ".config/gh") == 0 || strncasecmp(rel, ".config/gh/", 11) == 0 ||
          strcasecmp(rel, "Library/Keychains") == 0 || strncasecmp(rel, "Library/Keychains/", 18) == 0 ||
          strcasecmp(rel, ".netrc") == 0 || strcasecmp(rel, ".npmrc") == 0 ||
          strcasecmp(rel, ".pypirc") == 0 || strcasecmp(rel, ".docker/config.json") == 0) {
        hit = true;
      }
    }
    free(nhome);
  }
  free(norm);
  return hit;
}

static void free_dir_stack(char **stack, size_t depth) {
  for (size_t i = 0; i < depth; i++) free(stack[i]);
}

static void step_cd_dir(const StrList *vals, size_t idx, bool is_pipe, const char *home, char **cur_dir) {
  if (is_pipe || idx >= vals->len) return;
  const char *prog = vals->items[idx];
  if (strcmp(prog, "cd") == 0 || strcmp(prog, "z") == 0) {
    if (strcmp(prog, "z") == 0 && vals->len - idx == 2 && strcmp(vals->items[idx + 1], "-") == 0) {
      free(*cur_dir);
      *cur_dir = xstrdup("");
      return;
    }
    const char *arg = (idx + 1 < vals->len) ? vals->items[idx + 1] : (home ? home : "");
    char *nw = resolve_dir(*cur_dir, arg);
    if (nw[0]) {
      free(*cur_dir);
      *cur_dir = nw;
    } else {
      free(nw);
    }
  }
}

static int run_search_guard_cmd(const char *cmd, const char *cwd, bool code_mode, Buf *deny_out) {
  if (env_nonempty("SEARCH_GUARD_OFF") || !cmd || !cmd[0]) return 0;

  if (strstr(cmd, "codedb") != NULL &&
      re_match_line(cmd, "(^|[;&|[:space:]])codedb([[:space:]]+[^[:space:]]+)?[[:space:]]+word[[:space:]]", 0) &&
      !re_match_line(cmd, "\\|[[:space:]]*(head|wc|tail|sort|uniq|awk|bawk|sed|rg|bgrep|grep|cut)", 0)) {
    buf_put(deny_out,
            "'codedb word' is uncapped. Use 'codedb REPO explain SYM' or add '| head -40'.");
    return 2;
  }

  const char *umb_env = getenv("SEARCH_GUARD_UMBRELLA");
  Buf umb;
  buf_init(&umb);
  if (umb_env && umb_env[0]) {
    buf_put(&umb, umb_env);
  } else {
    const char *home = getenv("HOME");
    buf_printf(&umb, "%s/devv", home ? home : "");
  }
  if (cwd && strcmp(cwd, umb.data) == 0 &&
      re_match_line(cmd, "(^|;|&&|\\|\\|)[[:space:]]*(rg|bgrep|grep|egrep|fgrep)[[:space:]]", 0)) {
    char *cd_target = NULL;
    Buf after_cd;
    buf_init(&after_cd);
    regex_t cd_re;
    regcomp(&cd_re, "^[[:space:]]*cd[[:space:]]+([^[:space:];&|]+)", REG_EXTENDED);
    const char *p = cmd;
    for (;;) {
      const char *nl = strchr(p, '\n');
      size_t len = nl ? (size_t)(nl - p) : strlen(p);
      char *line = xstrdup_n(p, len);
      regmatch_t m[2];
      if (regexec(&cd_re, line, 2, m, 0) == 0) {
        free(cd_target);
        cd_target = xstrdup_n(line + m[1].rm_so, (size_t)(m[1].rm_eo - m[1].rm_so));
        buf_put(&after_cd, line + m[0].rm_eo);
      } else {
        buf_put(&after_cd, line);
      }
      if (nl) buf_putc(&after_cd, '\n');
      free(line);
      if (!nl) break;
      p = nl + 1;
    }
    regfree(&cd_re);

    Buf home_devv;
    buf_init(&home_devv);
    const char *home = getenv("HOME");
    buf_printf(&home_devv, "%s/devv", home ? home : "");

    bool cleared = false;
    if (!cd_target || cd_target[0] == '\0' || strcmp(cd_target, ".") == 0 ||
        strcmp(cd_target, umb.data) == 0 || strcmp(cd_target, "~/devv") == 0 ||
        strcmp(cd_target, home_devv.data) == 0) {
      cleared = true;
    }
    if (cleared && !has_subpath_arg(after_cd.data)) {
      buf_put(deny_out,
              "Search at the umbrella root denied. Use 'bgrep -n PAT REPO/'.");
      free(cd_target);
      buf_free(&after_cd);
      buf_free(&home_devv);
      buf_free(&umb);
      return 2;
    }
    free(cd_target);
    buf_free(&after_cd);
    buf_free(&home_devv);
  }
  buf_free(&umb);

  if (strstr(cmd, "cat") != NULL || strstr(cmd, "bat") != NULL) {
    char *s = strip_heredocs(cmd);
    const char *home = getenv("HOME");
    long max_lines = parse_max_lines();
    const char *span = code_mode ? "file(PATH).slice(A, N)" : "'bat -pp -r A:B FILE' or Read offset/limit";
    const char *locate = code_mode ? "tools.mcp__fff__grep({query, path}) or 'codedb REPO outline FILE'" : "'bgrep -n PAT FILE'";
    char *cur_dir = xstrdup((cwd && cwd[0]) ? cwd : ".");
    char *dir_stack[32];
    size_t dir_depth = 0;
    char paren_kind[64];
    size_t pdepth = 0;
    bool at_start = true;
    bool in_sq = false;
    bool in_dq = false;
    int rc = 0;

    for (size_t i = 0; s[i] && rc == 0;) {
      char c = s[i];
      if (in_sq) {
        if (c == '\'') in_sq = false;
        i++;
        continue;
      }
      if (in_dq) {
        if (c == '\\' && s[i + 1]) i++;
        else if (c == '"') in_dq = false;
        i++;
        continue;
      }
      if (c == '\\' && s[i + 1]) {
        i += 2;
        at_start = false;
        continue;
      }
      if (c == '\'' || c == '"') {
        if (c == '\'') in_sq = true;
        else in_dq = true;
        at_start = false;
        i++;
        continue;
      }
      if (c == '#' && (at_start || isspace((unsigned char)s[i - 1]))) {
        while (s[i] && s[i] != '\n') i++;
        continue;
      }
      if (c == '(') {
        bool is_subst = (i > 0 && (s[i - 1] == '$' || s[i - 1] == '<' || s[i - 1] == '>'));
        if (pdepth < sizeof(paren_kind)) paren_kind[pdepth++] = is_subst ? 'S' : 'P';
        if (!is_subst && dir_depth < 32) dir_stack[dir_depth++] = xstrdup(cur_dir);
        at_start = true;
        i++;
        continue;
      }
      if (c == ')') {
        char pk = (pdepth > 0) ? paren_kind[--pdepth] : 'P';
        if (pk == 'P') {
          if (dir_depth > 0) {
            free(cur_dir);
            cur_dir = dir_stack[--dir_depth];
          }
          at_start = true;
        }
        i++;
        continue;
      }
      if (strchr(";|&\n", c) != NULL ||
          (c == '{' && at_start && isspace((unsigned char)s[i + 1])) ||
          (c == '}' && at_start)) {
        at_start = true;
        i++;
        continue;
      }
      if (isspace((unsigned char)c)) {
        i++;
        continue;
      }
      if (!at_start) {
        i++;
        continue;
      }

      size_t seg_end = segment_end(s, i);
      bool is_pipe = false;
      bool piped_ok = seg_pipes_to_filter(s, seg_end, &is_pipe);
      StrList raws, vals;
      strlist_init(&raws);
      strlist_init(&vals);
      if (split_tokens_q(s + i, seg_end - i, &raws, &vals)) {
        size_t idx = skip_cmd_wrappers(&vals);
        step_cd_dir(&vals, idx, is_pipe, home, &cur_dir);
        if (idx < vals.len &&
            (strcmp(vals.items[idx], "cat") == 0 || strcmp(vals.items[idx], "bat") == 0) &&
            !piped_ok && !seg_has_unquoted_redir(s + i, seg_end - i)) {
          bool has_range = false;
          for (size_t k = idx + 1; k < vals.len; k++) {
            const char *v = vals.items[k];
            if (strncmp(v, "-r", 2) == 0 || strcmp(v, "--line-range") == 0 ||
                strncmp(v, "--line-range=", 13) == 0) {
              has_range = true;
              break;
            }
          }
          if (!has_range) {
            for (size_t k = idx + 1; k < vals.len; k++) {
              const char *v = vals.items[k];
              if (strcmp(vals.items[idx], "bat") == 0 && is_bat_valued_flag(v)) {
                k++;
                continue;
              }
              if (v[0] == '-') continue;
              if (raw_has_dynamic_expansion(raws.items[k])) continue;
              char *full = expand_shell_path(cur_dir, v, home);
              long lines = count_file_lines(full);
              if (lines > max_lines) {
                if (re_match_line(full, "[.](ts|tsx|swift)$", 0)) {
                  buf_printf(deny_out,
                             code_mode
                                 ? "%s has %ld lines. Use 'vesalius outline FILE --repo REPO', then %s."
                                 : "%s has %ld lines. Use 'vesalius outline FILE', then %s.",
                             v, lines, span);
                } else if (has_agy_read_ext(full)) {
                  buf_printf(deny_out,
                             code_mode
                                 ? "%s has %ld lines. Use 'codedb REPO outline FILE', then %s."
                                 : "%s has %ld lines. Use 'swarm-run recon --files FILE', then %s.",
                             v, lines, span);
                } else {
                  buf_printf(deny_out,
                             "%s has %ld lines. Use %s, then %s.",
                             v, lines, locate, span);
                }
                free(full);
                rc = 2;
                break;
              }
              free(full);
            }
          }
        }
      }
      strlist_free(&raws);
      strlist_free(&vals);
      at_start = false;
      i++;
    }

    free_dir_stack(dir_stack, dir_depth);
    free(cur_dir);
    free(s);
    if (rc) return rc;
  }

  return 0;
}

static void pr_deny(Buf *deny_out, const char *msg) {
  buf_printf(deny_out,
             "%s Use the pr skill to write ## Summary, ## Evidence, ## Merge Danger, then pass -F FILE.",
             msg);
}

static bool check_headings(const char *text, bool anchored, Buf *deny_out) {
  static const char *const headings[3] = { "Summary", "Evidence", "Merge Danger" };
  Buf missing;
  buf_init(&missing);
  for (int i = 0; i < 3; i++) {
    Buf pat;
    buf_init(&pat);
    buf_printf(&pat, "%s## %s", anchored ? "^" : "", headings[i]);
    if (!re_match_line(text, pat.data, 0)) {
      buf_printf(&missing, " \"## %s\"", headings[i]);
    }
    buf_free(&pat);
  }
  if (missing.len > 0) {
    Buf msg;
    buf_init(&msg);
    buf_printf(&msg, "Missing%s.", missing.data);
    pr_deny(deny_out, msg.data);
    buf_free(&msg);
    buf_free(&missing);
    return false;
  }
  buf_free(&missing);
  return true;
}

static char *strip_outer_quotes(const char *s) {
  size_t len = strlen(s);
  size_t start = 0;
  if (len > 0 && (s[0] == '"' || s[0] == '\'')) start = 1;
  if (len > start && (s[len - 1] == '"' || s[len - 1] == '\'')) len--;
  return xstrdup_n(s + start, len - start);
}

static int run_pr_body_guard_cmd(const char *cmd, const char *cwd, Buf *deny_out) {
  if (env_nonempty("PR_BODY_GUARD_OFF") || !cmd || !cmd[0]) return 0;

  const char *kind = NULL;
  if ((has_pair(cmd, "jj", "pr") || strstr(cmd, "jj-pr") != NULL) &&
      re_match_line(cmd, "(^|[;&|(])[[:space:]]*([A-Za-z_][A-Za-z0-9_]*=[^[:space:];&|]*[[:space:]]+)*(jj[[:space:]]+pr|nix[[:space:]]+run[[:space:]]+[^;&|]*jj-pr)([[:space:]]|$)", 0)) {
    kind = "jj";
    if (re_match_line(cmd, "[[:space:]](-n|--dry-run|-h|--help)([[:space:]]|$)", 0)) return 0;
  } else if (has_pair(cmd, "gh", "pr") &&
             re_match_line(cmd, "(^|[;&|(])[[:space:]]*([A-Za-z_][A-Za-z0-9_]*=[^[:space:];&|]*[[:space:]]+)*gh[[:space:]]+pr[[:space:]]+(create|edit)([[:space:]]|$)", 0)) {
    kind = "gh";
  } else {
    return 0;
  }

  regex_t flag_re;
  regcomp(&flag_re, "(^|[[:space:]])(-F|--body-file)(=|[[:space:]]+)(\"[^\"]*\"|'[^']*'|[^[:space:];&|]+)", REG_EXTENDED);
  char *last_flag = NULL;
  const char *p = cmd;
  for (;;) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    char *line = xstrdup_n(p, len);
    const char *lp = line;
    regmatch_t m[1];
    while (regexec(&flag_re, lp, 1, m, 0) == 0) {
      free(last_flag);
      last_flag = xstrdup_n(lp + m[0].rm_so, (size_t)(m[0].rm_eo - m[0].rm_so));
      if (m[0].rm_eo == 0) break;
      lp += m[0].rm_eo;
    }
    free(line);
    if (!nl) break;
    p = nl + 1;
  }
  regfree(&flag_re);

  if (!last_flag) {
    if (re_match_line(cmd, "[[:space:]](--body|-b)(=|[[:space:]])", 0)) {
      return check_headings(cmd, false, deny_out) ? 0 : 2;
    }
    if (strcmp(kind, "gh") == 0 && strstr(cmd, "pr create") != NULL) {
      pr_deny(deny_out, "gh pr create needs -F FILE.");
      return 2;
    }
    return 0;
  }

  regex_t strip_re;
  regcomp(&strip_re, "^[[:space:]]*(-F|--body-file)(=|[[:space:]]+)", REG_EXTENDED);
  regmatch_t sm[1];
  const char *raw_path = last_flag;
  if (regexec(&strip_re, last_flag, 1, sm, 0) == 0) raw_path = last_flag + sm[0].rm_eo;
  regfree(&strip_re);
  char *path = strip_outer_quotes(raw_path);
  free(last_flag);

  regex_t assign_re;
  regcomp(&assign_re, "(^|[;&|[:space:]])([A-Za-z_][A-Za-z0-9_]*)=([^[:space:];&|]+)", REG_EXTENDED);
  p = cmd;
  for (;;) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    char *line = xstrdup_n(p, len);
    const char *lp = line;
    regmatch_t am[4];
    while (regexec(&assign_re, lp, 4, am, 0) == 0) {
      char *name = xstrdup_n(lp + am[2].rm_so, (size_t)(am[2].rm_eo - am[2].rm_so));
      char *raw_val = xstrdup_n(lp + am[3].rm_so, (size_t)(am[3].rm_eo - am[3].rm_so));
      char *val = strip_outer_quotes(raw_val);
      free(raw_val);

      Buf braced, bare;
      buf_init(&braced);
      buf_init(&bare);
      buf_printf(&braced, "${%s}", name);
      buf_printf(&bare, "$%s", name);
      char *p1 = str_replace_all(path, braced.data, val);
      free(path);
      path = str_replace_all(p1, bare.data, val);
      free(p1);
      buf_free(&braced);
      buf_free(&bare);
      free(name);
      free(val);

      if (am[0].rm_eo == 0) break;
      lp += am[0].rm_eo;
    }
    free(line);
    if (!nl) break;
    p = nl + 1;
  }
  regfree(&assign_re);

  const char *home = getenv("HOME");
  if (home) {
    char *p1 = str_replace_all(path, "${HOME}", home);
    free(path);
    path = str_replace_all(p1, "$HOME", home);
    free(p1);
    if (strncmp(path, "~/", 2) == 0) {
      Buf hp;
      buf_init(&hp);
      buf_printf(&hp, "%s/%s", home, path + 2);
      free(path);
      path = buf_take(&hp);
    }
  }

  if (strchr(path, '$') != NULL) {
    Buf msg;
    buf_init(&msg);
    buf_printf(&msg, "Unresolved path \"%s\"; pass absolute.", path);
    pr_deny(deny_out, msg.data);
    buf_free(&msg);
    free(path);
    return 2;
  }

  if (path[0] != '/') {
    Buf ap;
    buf_init(&ap);
    buf_printf(&ap, "%s/%s", (cwd && cwd[0]) ? cwd : ".", path);
    free(path);
    path = buf_take(&ap);
  }

  char *body = read_file_all(path, NULL);
  if (!body) {
    Buf msg;
    buf_init(&msg);
    buf_printf(&msg, "Unreadable body file \"%s\".", path);
    pr_deny(deny_out, msg.data);
    buf_free(&msg);
    free(path);
    return 2;
  }
  free(path);

  bool ok = check_headings(body, true, deny_out);
  free(body);
  return ok ? 0 : 2;
}

typedef struct {
  char *word;
  size_t start;
  bool quoted;
  bool dash;
  bool evaluated;
  size_t scope;
  size_t index;
} Heredoc;

static size_t skip_continuations(const char *s, size_t at) {
  while (s[at] == '\\' && s[at + 1] == '\n') at += 2;
  return at;
}

static bool read_heredoc_word(const char *s, size_t at, Heredoc *doc) {
  Buf word;
  buf_init(&word);
  doc->quoted = false;
  at = skip_continuations(s, at);
  doc->dash = s[at] == '-';
  if (doc->dash) at++;
  while (s[at = skip_continuations(s, at)] == ' ' || s[at] == '\t') at++;
  char quote = '\0';
  for (; s[at]; at++) {
    char c = s[at];
    if (quote && c == quote) {
      quote = '\0';
    } else if (quote == '\'') {
      buf_putc(&word, c);
    } else if (c == '\\' && s[at + 1] == '\n') {
      at++;
    } else if (c == '\\' && s[at + 1] && (!quote || strchr("\"\\$\x60", s[at + 1]))) {
      if (!quote) doc->quoted = true;
      buf_putc(&word, s[++at]);
    } else if (!quote && (c == '\'' || c == '"')) {
      quote = c;
      doc->quoted = true;
    } else if (!quote && strchr(" \t\n;&|()<>\x60", c)) {
      break;
    } else {
      buf_putc(&word, c);
    }
  }
  bool found = word.len > 0 || doc->quoted;
  doc->word = buf_take(&word);
  if (!found) free(doc->word);
  return found;
}

static bool read_heredoc_body(char *s, size_t *in, size_t *out, const Heredoc *doc, bool keep, Buf *body) {
  bool done = false;
  size_t i = *in;
  while (s[i] && !done) {
    Buf line;
    buf_init(&line);
    buf_put(&line, "");
    size_t tabs = 0;
    while (s[i] && s[i] != '\n') {
      if (!doc->quoted && s[i] == '\\' && s[i + 1] == '\n') {
        i += 2;
        continue;
      }
      if (doc->dash && s[i] == '\t' && tabs == line.len) tabs++;
      if (!doc->quoted && s[i] == '\\' && s[i + 1]) buf_putc(&line, s[i++]);
      buf_putc(&line, s[i++]);
    }
    done = strcmp(line.data + tabs, doc->word) == 0;
    if (s[i] == '\n') {
      buf_putc(&line, '\n');
      i++;
    }
    if (body && !done) buf_put_n(body, line.data, line.len);
    if (keep) {
      memcpy(s + *out, line.data, line.len);
      *out += line.len;
    }
    buf_free(&line);
  }
  *in = i;
  return s[i] == '\0' && (!done || i == 0 || s[i - 1] != '\n');
}

static bool shifts_bits(const char *s, size_t at, const char *nest, size_t depth) {
  while (nest[depth] == 'P') depth--;
  if (nest[depth] == 'K' || nest[depth] == 'V') return true;
  if (nest[depth] != 'A') return false;
  const char *close = strstr(s + at, "))");
  return close && memchr(s + at, '\n', (size_t)(close - s) - at) == NULL;
}

typedef struct {
  char *kinds;
  size_t *starts;
  size_t *opens;
  size_t depth;
} Nest;

typedef struct {
  Buf body;
  size_t start;
  bool quoted;
  bool evaluated;
  bool printed;
  size_t scope;
  size_t *exits;
  size_t exit_count;
} ShellText;

typedef struct {
  ShellText *items;
  size_t len;
} ShellTextList;

static bool output_is_evaluated(const char *s, const Nest *nest);

static void push_nest(Nest *nest, char kind, size_t open, size_t start) {
  nest->depth++;
  nest->kinds[nest->depth] = kind;
  nest->opens[nest->depth] = open;
  nest->starts[nest->depth] = start;
}

static void add_shell_text(ShellTextList *list, Heredoc *doc, const char *body, bool printed) {
  doc->index = list->len;
  list->items = xrealloc(list->items, (list->len + 1) * sizeof *list->items);
  ShellText *code = &list->items[list->len++];
  *code = (ShellText){ .start = doc->start, .quoted = doc->quoted, .evaluated = doc->evaluated, .printed = printed, .scope = doc->scope };
  buf_put(&code->body, body);
}

static size_t output_scope(const Nest *nest) {
  size_t k = nest->depth;
  while (k > 0 && (nest->kinds[k] == 'P' || nest->kinds[k] == 'A')) k--;
  return k;
}

static void add_group_exit(ShellTextList *found, size_t open, size_t scope, size_t exit) {
  for (size_t i = found ? found->len : 0; i > 0; i--) {
    ShellText *code = &found->items[i - 1];
    if (code->start < open || code->scope != scope) continue;
    code->exits = xrealloc(code->exits, (code->exit_count + 1) * sizeof *code->exits);
    code->exits[code->exit_count++] = exit;
  }
}

typedef struct {
  size_t open;
  size_t depth;
  bool is_case;
} Block;

typedef struct {
  Block *items;
  size_t len;
} BlockList;

static void read_block_word(const char *s, size_t in, size_t out, Nest *nest, BlockList *blocks, ShellTextList *found) {
  static const char *const openers[] = { "{", "for", "while", "until", "select", "if", "case", NULL };
  static const char *const closers[] = { "}", "done", "fi", "esac", NULL };
  static const char *const leads[] = { "{", "while", "until", "if", "then", "do", "else", "elif", "!", "time", NULL };
  size_t start = nest->starts[nest->depth];
  if (start > out || start + strspn(s + start, SPACES) < out) return;
  size_t len = strcspn(s + in, SPACES ";&|()<>");
  if (len == 0 || len > 6) return;
  if (span_in(s + in, len, openers)) {
    blocks->items = xrealloc(blocks->items, (blocks->len + 1) * sizeof *blocks->items);
    blocks->items[blocks->len++] = (Block){ out, nest->depth, strncmp(s + in, "case", 4) == 0 };
  } else if (span_in(s + in, len, closers) && blocks->len && blocks->items[blocks->len - 1].depth == nest->depth) {
    add_group_exit(found, blocks->items[--blocks->len].open, output_scope(nest), out + len);
  }
  if (span_in(s + in, len, leads)) nest->starts[nest->depth] = out + len;
}

static void put_escapes(Buf *out, const char *s, bool quotes) {
  static const char names[] = "ntrabefv\\";
  static const char values[] = "\n\t\r\a\b\033\f\v\\";
  for (; *s; s++) {
    if (*s != '\\' || !s[1]) {
      buf_putc(out, *s);
      continue;
    }
    s++;
    const char *name = strchr(names, *s);
    int base = *s == 'x' ? 16 : 8;
    size_t digits = *s == 'x' ? strspn(s + 1, "0123456789abcdefABCDEF") : strspn(s, "01234567");
    if (name) {
      buf_putc(out, values[name - names]);
    } else if (*s == 'c') {
      return;
    } else if (digits) {
      size_t most = base == 16 ? 2 : *s == '0' ? 4 : 3;
      char number[8] = "";
      if (base == 16) s++;
      if (digits > most) digits = most;
      memcpy(number, s, digits);
      char byte = (char)strtol(number, NULL, base);
      if (byte) buf_putc(out, byte);
      s += digits - 1;
    } else {
      if (!quotes || !strchr("'\"", *s)) buf_putc(out, '\\');
      buf_putc(out, *s);
    }
  }
}

static bool starts_print_command(const char *s, size_t at) {
  size_t len = strncmp(s + at, "echo", 4) == 0 ? 4 : strncmp(s + at, "printf", 6) == 0 ? 6 : 0;
  return len && isspace((unsigned char)s[at + len]);
}

static void add_here_string(ShellTextList *found, const char *s, size_t at, const Heredoc *doc) {
  Heredoc word = *doc;
  while (s[at = skip_continuations(s, at)] == ' ' || s[at] == '\t') at++;
  Buf text;
  buf_init(&text);
  if (s[at] == '$' && s[at + 1] == '\'') {
    size_t end = at + 2;
    while (s[end] && s[end] != '\'') end += s[end] == '\\' && s[end + 1] ? 2 : 1;
    char *raw = xstrdup_n(s + at + 2, end - at - 2);
    put_escapes(&text, raw, true);
    free(raw);
  } else if (read_heredoc_word(s, at, &word)) {
    buf_put(&text, word.dash ? "-" : "");
    buf_put(&text, word.word);
    free(word.word);
  }
  buf_putc(&text, '\n');
  word.quoted = true;
  add_shell_text(found, &word, text.data, false);
  buf_free(&text);
}

static bool scan_shell_text(char *s, bool join, ShellTextList *found) {
  Heredoc docs[16];
  size_t doc_count = 0;
  bool ends_in_body = false;
  size_t room = strlen(s) + 2;
  size_t *offsets = xmalloc(room * 2 * sizeof *offsets);
  Nest nest = { xmalloc(room), offsets, offsets + room, 0 };
  size_t in = 0;
  size_t out = 0;
  bool word_start = true;
  bool hash = false;
  BlockList blocks = { NULL, 0 };
  nest.kinds[0] = 'N';
  nest.starts[0] = 0;

  while (s[in]) {
    char c = s[in];
    char next = s[in + 1];
    char kind = nest.kinds[nest.depth];
    bool in_dq = kind == 'D';
    if (word_start && !hash && !strchr("DVK", kind)) read_block_word(s, in, out, &nest, &blocks, found);
    size_t start = nest.starts[nest.depth];
    if (join && word_start && !in_dq && !hash && memchr(nest.kinds, 'D', nest.depth) && strncmp(s + in, "case", 4) == 0) break;
    bool breaks = strchr(" \t\n;&|()<>", c) != NULL;
    size_t len = 1;
    if (found && !in_dq && !hash && (word_start || (in > 0 && s[in - 1] == '/')) && starts_print_command(s, in) &&
        !(found->len && found->items[found->len - 1].printed && found->items[found->len - 1].start == start)) {
      Heredoc print = { NULL, start, true, false, output_is_evaluated(s, &nest), output_scope(&nest), 0 };
      add_shell_text(found, &print, "", true);
    }
    if (c == '\n' || (c == '\x60' && kind == 'B')) hash = false;
    else if (c == '#' && word_start) hash = true;

    if (c == '\\' && next && (in_dq || !hash)) {
      bool opens_twice = s[in + 2] == '(' && out > 0 && s[out - 1] == '(';
      if (join && next == '\n' && !hash && !opens_twice) {
        in += 2;
        continue;
      }
      len = 2;
      if (next == '\n') breaks = word_start;
    } else if (hash && !in_dq) {
      breaks = false;
    } else if (c == '"') {
      if (in_dq) nest.depth--;
      else push_nest(&nest, 'D', out, start);
      hash = false;
    } else if (!in_dq && c == '<' && next == '<') {
      len = s[in + 2] == '<' ? 3 : 2;
      if (len == 3 && found) {
        Heredoc word = { NULL, start, true, false, output_is_evaluated(s, &nest), output_scope(&nest), 0 };
        add_here_string(found, s, in + 3, &word);
      }
      if (len == 2 && doc_count < sizeof docs / sizeof *docs && !shifts_bits(s, in, nest.kinds, nest.depth) &&
          read_heredoc_word(s, in + 2, &docs[doc_count])) {
        docs[doc_count].start = start;
        docs[doc_count].evaluated = found && output_is_evaluated(s, &nest);
        docs[doc_count].scope = output_scope(&nest);
        if (found) add_shell_text(found, &docs[doc_count], "", false);
        doc_count++;
      }
    } else if (next == '(' && (c == '$' || (!in_dq && (c == '<' || c == '>')))) {
      push_nest(&nest, 'S', out, out + 2);
      len = 2;
      breaks = true;
      hash = false;
    } else if (!in_dq && c == '$' && (next == '{' || next == '[')) {
      push_nest(&nest, next == '{' ? 'V' : 'K', out, start);
      len = 2;
    } else if ((c == '}' && kind == 'V') || (c == ']' && kind == 'K')) {
      nest.depth--;
    } else if (c == '\x60') {
      breaks = kind != 'B';
      if (breaks) push_nest(&nest, 'B', out, out + 1);
      else nest.depth--;
      hash = false;
    } else if (!in_dq && (c == '\'' || (c == '$' && next == '\''))) {
      size_t end = in + (c == '$' ? 2 : 1);
      while (s[end] && s[end] != '\'') end += c == '$' && s[end] == '\\' && s[end + 1] ? 2 : 1;
      len = end - in + (s[end] != '\0');
    } else if (!in_dq && c == '(' && kind != 'V') {
      push_nest(&nest, out > 0 && s[out - 1] == '(' ? 'A' : 'P', out, out + 1);
    } else if (!in_dq && c == ')') {
      bool ends_pattern = blocks.len && blocks.items[blocks.len - 1].is_case && blocks.items[blocks.len - 1].depth == nest.depth;
      breaks = kind != 'S' || ends_pattern;
      if (strchr("SPA", kind) && !ends_pattern) {
        nest.depth--;
        while (blocks.len && blocks.items[blocks.len - 1].depth > nest.depth) blocks.len--;
        if (kind != 'S') add_group_exit(found, nest.opens[nest.depth + 1], output_scope(&nest), out + 1);
      } else {
        nest.starts[nest.depth] = out + 1;
      }
    } else if (!in_dq && (strchr(";|\n", c) || (c == '&' && next != '>' && (out == 0 || !strchr("<>", s[out - 1]))))) {
      nest.starts[nest.depth] = out + 1;
    }
    memmove(s + out, s + in, len);
    out += len;
    in += len;
    word_start = breaks;
    if (c == '\n' && !in_dq && doc_count) {
      for (size_t k = 0; k < doc_count; k++) {
        ends_in_body = read_heredoc_body(s, &in, &out, &docs[k], join, found ? &found->items[docs[k].index].body : NULL);
        free(docs[k].word);
      }
      doc_count = 0;
    }
  }
  for (size_t k = 0; k < doc_count; k++) free(docs[k].word);
  memmove(s + out, s + in, strlen(s + in) + 1);
  free(blocks.items);
  free(nest.kinds);
  free(offsets);
  return ends_in_body;
}

static char *strip_heredocs(const char *cmd) {
  char *text = xstrdup(cmd);
  bool ends_in_body = strstr(cmd, "<<") != NULL && scan_shell_text(text, false, NULL);
  Buf out;
  buf_init(&out);
  buf_put(&out, text);
  if (!ends_in_body) buf_putc(&out, '\n');
  free(text);
  return buf_take(&out);
}

static bool span_in(const char *s, size_t len, const char *const *set) {
  for (; *set; set++) {
    if (strlen(*set) == len && strncmp(s, *set, len) == 0) return true;
  }
  return false;
}

static const char *skip_cmd_prefix(const char *s) {
  static const char *const words[] = { "sudo", "time", "nohup", "exec", "command", "env", "xargs", NULL };
  for (;;) {
    size_t len = strcspn(s, SPACES);
    if (!s[len] || (!is_assignment(s) && !span_in(s, len, words))) return s;
    s = skip_space(s + len);
  }
}

static void extract_segments(const char *cmd_no_hd, bool blank, StrList *out) {
  Buf raw;
  buf_init(&raw);
  size_t n = strlen(cmd_no_hd);
  char *s = xmalloc(n + 2);
  memcpy(s, cmd_no_hd, n);
  if (n == 0 || cmd_no_hd[n - 1] != '\n') {
    s[n++] = '\n';
  }
  s[n] = '\0';

  size_t nest_cap = 256;
  char *nest = xmalloc(nest_cap);
  size_t depth = 0;
  nest[0] = 'N';
  char prev = '\n';

  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    char c2 = (i + 1 < n) ? s[i + 1] : '\0';
    if (depth + 2 >= nest_cap) {
      nest_cap *= 2;
      nest = xrealloc(nest, nest_cap);
    }
    if (nest[depth] == 'D') {
      if (c == '\\') {
        if (blank) {
          buf_put(&raw, "__");
        } else {
          buf_putc(&raw, c);
          if (c2) buf_putc(&raw, c2);
        }
        i++;
      } else if (c == '"') {
        depth--;
        buf_putc(&raw, c);
      } else if (c == '$' && c2 == '(') {
        nest[++depth] = 'S';
        buf_putc(&raw, '\n');
        i++;
      } else if (c == '`') {
        nest[++depth] = 'B';
        buf_putc(&raw, '\n');
      } else if (blank) {
        buf_putc(&raw, '_');
      } else {
        buf_putc(&raw, c == '\n' ? ' ' : c);
      }
      continue;
    }

    if (c == '\\') {
      if (blank) {
        buf_put(&raw, "\\_");
      } else {
        buf_putc(&raw, c);
        if (c2) buf_putc(&raw, c2);
      }
      i++;
    } else if (c == '\'' || (c == '$' && c2 == '\'')) {
      size_t j = i + (c == '\'' ? 1 : 2);
      while (j < n && s[j] != '\'') {
        if (c != '\'' && s[j] == '\\') {
          j += 2;
        } else {
          j += 1;
        }
      }
      size_t end = (j < n) ? (j + 1) : n;
      for (size_t k = i; k < end; k++) {
        if (blank) {
          buf_putc(&raw, '_');
        } else {
          buf_putc(&raw, s[k] == '\n' ? ' ' : s[k]);
        }
      }
      i = j;
    } else if (c == '"') {
      nest[++depth] = 'D';
      buf_putc(&raw, c);
    } else if (c == '#' &&
               (prev == ' ' || prev == '\t' || prev == '\n' || prev == '\r' ||
                prev == ';' || prev == '&' || prev == '|' || prev == '(' || prev == '`')) {
      while (i + 1 < n && s[i + 1] != '\n') i++;
    } else if ((c == '&' && c2 == '&') || (c == '|' && c2 == '|') || (c == '$' && c2 == '(')) {
      if (c == '$') nest[++depth] = 'S';
      buf_putc(&raw, '\n');
      i++;
    } else if ((c == '<' || c == '>') && c2 == '(') {
      nest[++depth] = 'S';
      buf_putc(&raw, '\n');
      i++;
    } else if (c == '|' || c == ';') {
      buf_putc(&raw, '\n');
    } else if (c == '(') {
      nest[++depth] = 'P';
      buf_put(&raw, "\n(\n");
    } else if (c == ')' && nest[depth] == 'S') {
      depth--;
      buf_putc(&raw, c);
    } else if (c == ')' && nest[depth] == 'P') {
      depth--;
      buf_put(&raw, "\n)\n");
    } else if (c == '{' &&
               (prev == ' ' || prev == '\t' || prev == '\n' || prev == '\r' ||
                prev == ';' || prev == '&' || prev == '|' || prev == '(') &&
               (c2 == ' ' || c2 == '\t' || c2 == '\n' || c2 == '\r')) {
      buf_putc(&raw, '\n');
    } else if (c == '}' &&
               (prev == ' ' || prev == '\t' || prev == '\n' || prev == '\r' ||
                prev == ';' || prev == '&' || prev == '|')) {
      buf_putc(&raw, '\n');
    } else if (c == '`' && nest[depth] == 'B') {
      depth--;
      buf_putc(&raw, c);
    } else if (c == '`') {
      nest[++depth] = 'B';
      buf_putc(&raw, '\n');
    } else {
      buf_putc(&raw, c);
    }
    prev = c;
  }
  free(nest);
  free(s);

  for (char *p = raw.data; p;) {
    char *nl = strchr(p, '\n');
    if (nl) *nl = '\0';
    strlist_push(out, xstrdup(skip_cmd_prefix(skip_space(p))));
    p = nl ? nl + 1 : NULL;
  }
  buf_free(&raw);
}

static bool any_seg(const StrList *segs, bool (*test)(const char *)) {
  for (size_t i = 0; i < segs->len; i++) {
    if (test(segs->items[i])) return true;
  }
  return false;
}

static bool edits_in_place(const char *seg) {
  if (strncmp(seg, "perl", 4) != 0 && strncmp(seg, "ruby", 4) != 0) return false;
  const char *p = seg + 4;
  while (isspace((unsigned char)*p)) {
    p = skip_space(p);
    if (*p++ != '-') return false;
    for (; isalnum((unsigned char)*p); p++) {
      if (*p == 'i') return true;
    }
    p += strcspn(p, SPACES);
  }
  return false;
}

static bool has_inline_flag(const char *s) {
  for (const char *p = strchr(s, '-'); p; p = strchr(p + 1, '-')) {
    if ((p[1] == 'c' || p[1] == 'e') && p > s && is_blank_char(p[-1]) && is_blank_char(p[2])) return true;
  }
  return false;
}

static bool runs_sed_in_place(const char *s) {
  for (const char *p = strstr(s, "sed"); p; p = strstr(p + 1, "sed")) {
    if (p > s && !isspace((unsigned char)p[-1]) && !strchr(";&|(`", p[-1])) continue;
    const char *q = p + 3;
    while (is_blank_char(*q)) q++;
    if (q == p + 3 || *q++ != '-') continue;
    if (strncmp(q, "-in-place", 9) == 0) return true;
    for (; isalpha((unsigned char)*q); q++) {
      if (*q == 'i') return true;
    }
  }
  return false;
}

static bool streams_convex_logs(const char *seg) {
  return re_match_line(seg,
                       "^[[:space:]]*([A-Za-z_][A-Za-z0-9_]*=[^[:space:]]*[[:space:]]+)*"
                       "((bunx|npx|pnpx|bun|pnpm|npm|yarn)[[:space:]]+((--bun|x|exec|run|dlx)[[:space:]]+)*)?"
                       "convex[[:space:]]+logs([[:space:]]|$)",
                       0) &&
         !re_match_line(seg, "[[:space:]](--help|-h)([[:space:]]|$)", 0);
}

static bool offset_in_quotes(const char *s, size_t pos);

enum {
  SLEEP_MAX_SECONDS = 60,
  POLL_MAX_SECONDS = 120,
  CODE_MODE_WAIT_MAX_SECONDS = 300,
  SHORT_WAIT_FREE_SECONDS = 5,
  SHORT_WAITS_MAX_SECONDS = 120,
  SHORT_WAITS_WINDOW_SECONDS = 600,
};

static bool starts_command(const char *cmd, size_t at) {
  static const char *const keywords[] = { "do", "then", "else", "if", NULL };
  while (at > 0 && (cmd[at - 1] == ' ' || cmd[at - 1] == '\t')) at--;
  if (at == 0 || strchr(";|&\n({\x60", cmd[at - 1])) return true;
  for (size_t i = 0; keywords[i]; i++) {
    size_t n = strlen(keywords[i]);
    if (at >= n && strncmp(cmd + at - n, keywords[i], n) == 0 &&
        (at == n || isspace((unsigned char)cmd[at - n - 1]) || cmd[at - n - 1] == ';')) {
      return true;
    }
  }
  return false;
}

static double sleep_seconds(const char *p) {
  double total = 0;
  for (;;) {
    p += strspn(p, " \t");
    if (!isdigit((unsigned char)*p) && *p != '.') return total;
    char *unit;
    double value = strtod(p, &unit);
    if (unit == p) return total;
    if (*unit == 'm') value *= 60;
    else if (*unit == 'h') value *= 3600;
    else if (*unit == 'd') value *= 86400;
    if (*unit && strchr("smhd", *unit)) unit++;
    if (*unit && !isspace((unsigned char)*unit) && !strchr(";|&)", *unit)) return total;
    total += value;
    p = unit;
  }
}

static bool ends_in_background(const char *cmd, size_t at) {
  int depth = 0;
  int level = 0;
  bool list_ended = false;
  for (size_t i = at; cmd[i]; i++) {
    if (offset_in_quotes(cmd, i)) continue;
    char c = cmd[i];
    if (c == '(') {
      depth++;
    } else if (c == ')') {
      depth--;
      if (depth < level) {
        level = depth;
        list_ended = false;
      }
    } else if (depth == level && !list_ended) {
      if (c == ';' || c == '\n') {
        list_ended = true;
      } else if (c == '&' && cmd[i + 1] == '&') {
        i++;
      } else if (c == '&' && cmd[i + 1] != '>' && cmd[i - 1] != '>' && cmd[i - 1] != '<') {
        return true;
      }
    }
  }
  return false;
}

static bool sleeps_too_long(const char *cmd, double max) {
  for (const char *p = cmd; (p = strstr(p, "sleep")) != NULL; p += 5) {
    size_t at = (size_t)(p - cmd);
    if (p[5] != ' ' && p[5] != '\t') continue;
    if (at >= 5 && strncmp(p - 5, "/bin/", 5) == 0) at -= 5;
    if (offset_in_quotes(cmd, at) || !starts_command(cmd, at)) continue;
    if (sleep_seconds(p + 5) > max && !ends_in_background(cmd, at)) return true;
  }
  return false;
}

static const char *next_word(const char *p, const char *end, size_t *len) {
  while (p < end && (isspace((unsigned char)*p) || *p == ';')) p++;
  const char *start = p;
  int depth = 0;
  char quote = '\0';
  while (p < end && (quote || depth > 0 || (!isspace((unsigned char)*p) && !strchr(";|&", *p)))) {
    if (quote) {
      if (*p == quote) quote = '\0';
    } else if (*p == '\'' || *p == '"') quote = *p;
    else if (*p == '(') depth++;
    else if (*p == ')' && depth-- == 0) break;
    p++;
  }
  *len = (size_t)(p - start);
  return start;
}

static double loop_word_count(const char *word, size_t len) {
  char text[64];
  if (len >= sizeof text) return 1;
  memcpy(text, word, len);
  text[len] = '\0';
  double a, b, step;
  char tail;
  if (sscanf(text, "$(seq %lf %lf %lf%c", &a, &step, &b, &tail) == 4 && tail == ')' && step != 0) {
    return b >= a ? (b - a) / step + 1 : 1;
  }
  if (sscanf(text, "$(seq %lf %lf%c", &a, &b, &tail) == 3 && tail == ')') return b >= a ? b - a + 1 : 1;
  if (sscanf(text, "$(seq %lf%c", &b, &tail) == 2 && tail == ')') return b > 1 ? b : 1;
  long first, last;
  if (sscanf(text, "{%ld..%ld%c", &first, &last, &tail) == 3 && tail == '}') return (double)labs(last - first) + 1;
  return 1;
}

static bool word_at(const char *cmd, size_t at, const char *word) {
  size_t n = strlen(word);
  if (strncmp(cmd + at, word, n) != 0) return false;
  if (cmd[at + n] && !isspace((unsigned char)cmd[at + n]) && !strchr(";|&)", cmd[at + n])) return false;
  return !offset_in_quotes(cmd, at) && starts_command(cmd, at);
}

static size_t loop_end(const char *cmd, size_t at) {
  int depth = 1;
  for (size_t i = at; cmd[i]; i++) {
    if (!strchr("fwud", cmd[i])) continue;
    if (word_at(cmd, i, "for") || word_at(cmd, i, "while") || word_at(cmd, i, "until")) depth++;
    else if (word_at(cmd, i, "done") && --depth == 0) return i;
  }
  return 0;
}

static double range_wait(const char *cmd, size_t from, size_t to, bool *polls);

static double for_loop_wait(const char *cmd, size_t at, size_t *end, bool *polls) {
  size_t body = at + 3;
  while (cmd[body] && !(cmd[body] == 'd' && word_at(cmd, body, "do"))) body++;
  *end = cmd[body] ? loop_end(cmd, body + 2) : 0;
  if (!*end) return 0;

  size_t len;
  const char *word = next_word(cmd + at + 3, cmd + body, &len);
  word = next_word(word + len, cmd + body, &len);
  if (len != 2 || strncmp(word, "in", 2) != 0) return 0;
  double rounds = 0;
  for (word = next_word(word + len, cmd + body, &len); len > 0; word = next_word(word + len, cmd + body, &len)) {
    rounds += loop_word_count(word, len);
  }

  const char *first = next_word(cmd + body + 2, cmd + *end, &len);
  if ((len == 5 && strncmp(first, "sleep", 5) == 0) || (len == 10 && strncmp(first, "/bin/sleep", 10) == 0)) *polls = true;
  double seconds = range_wait(cmd, body + 2, *end, polls);
  return ends_in_background(cmd, *end) ? 0 : rounds * seconds;
}

static double range_wait(const char *cmd, size_t from, size_t to, bool *polls) {
  double seconds = 0;
  for (size_t i = from; i < to; i++) {
    size_t skip = strncmp(cmd + i, "/bin/", 5) == 0 ? 5 : 0;
    if (cmd[i] == 'b' && word_at(cmd, i, "break")) {
      *polls = true;
    } else if (cmd[i] == 'f' && word_at(cmd, i, "for")) {
      size_t end;
      seconds += for_loop_wait(cmd, i, &end, polls);
      if (end) i = end;
    } else if (strncmp(cmd + i + skip, "sleep", 5) == 0 && word_at(cmd, i, skip ? "/bin/sleep" : "sleep")) {
      if (!ends_in_background(cmd, i)) seconds += sleep_seconds(cmd + i + skip + 5);
      i += skip + 4;
    }
  }
  return seconds;
}

static bool polls_too_long(const char *cmd, double max) {
  for (size_t i = 0; cmd[i]; i++) {
    if (cmd[i] != 'f' || !word_at(cmd, i, "for")) continue;
    bool polls = false;
    size_t end;
    if (for_loop_wait(cmd, i, &end, &polls) > max && polls) return true;
    if (end) i = end;
  }
  return false;
}

static bool guards_other_agent = false;

static const char *wait_advice(bool code_mode) {
  if (guards_other_agent) {
    return "Start the job as 'JOB > LOG 2>&1 &', do other work, then check LOG once with a short command. "
           "If only time has to pass, stop and tell the user when to continue.";
  }
  if (code_mode) return "Await the command you are waiting for with .timeout(ms), or call Poll, which returns when it ends.";
  return "Start the job with run_in_background: true, which reports when it ends, or use Monitor. "
         "If only time has to pass, run the sleep itself with run_in_background: true.";
}

static bool starts_job(const char *cmd) {
  for (size_t i = 0; cmd[i]; i++) {
    if (cmd[i] != '&') continue;
    if (cmd[i + 1] == '&') {
      i++;
    } else if (cmd[i + 1] != '>' && (i == 0 || !strchr("<>|", cmd[i - 1])) && !offset_in_quotes(cmd, i)) {
      return true;
    }
  }
  return false;
}

static char *short_waits_path(const JVal *root) {
  const char *transcript = jobj_str(root, "transcript_path");
  const char *agent = jobj_str(root, "agent_id");
  size_t len = transcript ? strlen(transcript) : 0;
  if (len <= 6 || transcript[0] != '/' || strcmp(transcript + len - 6, ".jsonl") != 0) return NULL;
  if (agent && strchr(agent, '/')) return NULL;
  Buf path;
  buf_init(&path);
  buf_put_n(&path, transcript, len - 6);
  if (!mkdir_p(path.data)) {
    buf_free(&path);
    return NULL;
  }
  buf_printf(&path, "/short-waits%s%s", agent ? "-" : "", agent ? agent : "");
  return buf_take(&path);
}

static double recent_waits(const char *state, long long now) {
  double total = 0;
  double planned = 0;
  long long since = 0;
  for (const char *line = state; line && *line;) {
    long long at;
    double seconds;
    if (sscanf(line, "%lld %lf", &at, &seconds) == 2 && now - at < SHORT_WAITS_WINDOW_SECONDS) {
      total += planned < at - since ? planned : at - since;
      planned = seconds;
      since = at;
    }
    line = strchr(line, '\n');
    if (line) line++;
  }
  return total + (planned < now - since ? planned : now - since);
}

static bool short_waits_add_up(const JVal *root, const char *cmd) {
  const JVal *background = jobj_get(jobj_get(root, "tool_input"), "run_in_background");
  if (!strstr(cmd, "sleep") || (background && background->type == J_BOOL && background->u.b)) return false;
  char *typed = strip_heredocs(cmd);
  bool polls = false;
  double seconds = starts_job(typed) ? 0 : range_wait(typed, 0, strlen(typed), &polls);
  free(typed);
  if (seconds <= SHORT_WAIT_FREE_SECONDS) return false;
  char *path = short_waits_path(root);
  if (!path) return false;
  char *state = read_file_all(path, NULL);
  long long now = (long long)time(NULL);
  bool over = recent_waits(state, now) + (polls ? 0 : seconds) > SHORT_WAITS_MAX_SECONDS;
  free(state);
  int fd = over ? -1 : open(path, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0600);
  if (fd >= 0) {
    fd_printf(fd, "%lld %.1f\n", now, seconds);
    close(fd);
  }
  free(path);
  return over;
}

static bool is_cat_or_tee(const char *s) {
  return (strncmp(s, "cat", 3) == 0 || strncmp(s, "tee", 3) == 0) && (!s[3] || isspace((unsigned char)s[3]));
}

static bool opens_heredoc(const char *seg) {
  return is_cat_or_tee(seg) && strstr(seg, "<<") != NULL;
}

static const char *echo_args(const char *s) {
  for (;;) {
    size_t n = strncmp(s, "echo", 4) == 0 ? 4 : strncmp(s, "printf", 6) == 0 ? 6 : 0;
    if (n && isspace((unsigned char)s[n])) return s + n;
    s += strcspn(s, "&" SPACES);
    if (!*s++) return NULL;
  }
}

static bool runs_echo(const char *seg) {
  return echo_args(seg) != NULL;
}

static const char *redirect_operand(const char *gt) {
  return skip_space(gt + (gt[1] == '>' ? 2 : 1));
}

static bool echoes_to_file(const char *seg) {
  static const char *const roots[] = { "Users", "home", "private", "tmp", "var", "opt", "etc", NULL };
  const char *end;
  for (const char *args = echo_args(seg); args; args = echo_args(end)) {
    end = args + strcspn(args, "&");
    for (const char *p = args; (p = memchr(p, '>', (size_t)(end - p))) != NULL; p++) {
      const char *op = redirect_operand(p);
      if (*op == '/') {
        size_t len = strcspn(op + 1, "/");
        if (op[1 + len] && span_in(op + 1, len, roots)) return true;
      } else if (*op && *op != '&' && *op != '>') {
        return true;
      }
    }
  }
  return false;
}

static char *drop_devnull(const char *s) {
  Buf out;
  buf_init(&out);
  const char *p = s;
  for (const char *gt = strchr(p, '>'); gt; gt = strchr(gt, '>')) {
    const char *op = redirect_operand(gt);
    if (strncmp(op, "/dev/null", 9) != 0) {
      gt++;
      continue;
    }
    while (gt > p && isdigit((unsigned char)gt[-1])) gt--;
    buf_put_n(&out, p, (size_t)(gt - p));
    p = gt = op + 9;
  }
  buf_put(&out, p);
  return buf_take(&out);
}

static const char *tee_operand(const char *s) {
  if (strncmp(s, "tee", 3) != 0 || !isspace((unsigned char)s[3])) return NULL;
  const char *p = skip_space(s + 3);
  if (strncmp(p, "-a", 2) == 0 && isspace((unsigned char)p[2])) p = skip_space(p + 2);
  return *p && *p != '-' && *p != '<' ? p : NULL;
}

static const char *next_redirect(const char *s, const char *stop) {
  for (const char *p = strchr(s, '>'); p; p = strchr(p + 1, '>')) {
    const char *op = redirect_operand(p);
    if (*op && !strchr(stop, *op)) return op;
  }
  return NULL;
}

static void collect_write_targets(const StrList *segs, bool (*writes)(const char *), StrList *targets) {
  for (size_t i = 0; i < segs->len; i++) {
    if (!writes(segs->items[i])) continue;
    char *cleaned = drop_devnull(segs->items[i]);
    const char *p = cleaned;
    for (;;) {
      const char *stop = "-<" SPACES;
      const char *op = tee_operand(p);
      if (!op) {
        stop = "&>;|" SPACES;
        op = next_redirect(p, stop);
      }
      if (!op) break;
      size_t len = strcspn(op, stop);
      strlist_push(targets, xstrdup_n(op, len));
      p = op + len;
    }
    free(cleaned);
  }
}

static bool in_scratch(const char *path) {
  const char *p = strncmp(path, "/private", 8) == 0 ? path + 8 : path;
  if (strncmp(p, "/tmp/claude-", 12) == 0) {
    size_t digits = strspn(p + 12, "0123456789");
    if (digits > 0 && p[12 + digits] == '/') return true;
  }
  for (p = strstr(path, "/scratchpad"); p; p = strstr(p + 1, "/scratchpad")) {
    if (!p[11] || p[11] == '/') return true;
  }
  return false;
}

static char *assigned_value(const char *cmd, const char *name) {
  size_t n = strlen(name);
  for (const char *p = strstr(cmd, name); p; p = strstr(p + 1, name)) {
    if (p[n] != '=' || (p > cmd && !strchr(";&" SPACES, p[-1]))) continue;
    size_t len = strcspn(p + n + 1, ";&" SPACES);
    if (len > 0) return xstrdup_n(p + n + 1, len);
  }
  return NULL;
}

static bool offset_in_quotes(const char *s, size_t pos);

static char *cd_operand(const char *p, const char **end) {
  Buf b;
  buf_init(&b);
  char quote = 0;
  for (; *p; p++) {
    if (quote) {
      if (*p == quote) {
        quote = 0;
        continue;
      }
    } else if (*p == '\'' || *p == '"') {
      quote = *p;
      continue;
    } else if (strchr(" \t\n;&|()<>", *p)) {
      break;
    }
    buf_putc(&b, *p);
  }
  *end = p;
  return buf_take(&b);
}

static size_t and_chain_end(const char *cmd, size_t from) {
  size_t i = from;
  for (; cmd[i]; i++) {
    char c = cmd[i];
    char next = cmd[i + 1];
    if (c != ';' && c != '\n' && c != '&' && c != '|') continue;
    if (offset_in_quotes(cmd, i)) continue;
    if (c == '&' && next == '&') {
      i++;
      continue;
    }
    if (c == '&' && (next == '>' || (i > 0 && cmd[i - 1] == '>'))) continue;
    if (c == '|' && next != '|') continue;
    break;
  }
  return i;
}

static size_t subshell_close(const char *cmd, size_t open_paren) {
  bool in_sq = false;
  bool in_dq = false;
  int depth = 1;
  for (size_t i = open_paren + 1; cmd[i]; i++) {
    char c = cmd[i];
    if (in_sq) {
      if (c == '\'') in_sq = false;
      continue;
    }
    if (in_dq) {
      if (c == '\\' && cmd[i + 1]) i++;
      else if (c == '"') in_dq = false;
      continue;
    }
    if (c == '\\' && cmd[i + 1]) {
      i++;
      continue;
    }
    if (c == '\'') in_sq = true;
    else if (c == '"') in_dq = true;
    else if (c == '(') depth++;
    else if (c == ')' && --depth == 0) return i;
  }
  return strlen(cmd);
}

static bool relative_writes_in_scratch(const char *cmd) {
  regex_t cd_re, redir_re;
  regcomp(&cd_re, "(^|[;&|({[:space:]])(cd|z|pushd|popd)([[:space:]]|$)", REG_EXTENDED);
  regcomp(&redir_re, ">>?[[:space:]]*[^&[:space:]>/]|(^|[;&|[:space:]])tee[[:space:]]+(-a[[:space:]]+)?[^-[:space:]/<]", REG_EXTENDED | REG_NOSUB);
  size_t pos = 0;
  size_t stop = strlen(cmd);
  bool entered = false;
  bool ok = true;
  regmatch_t m[3];

  while (ok && pos < stop && regexec(&cd_re, cmd + pos, 3, m, pos ? REG_NOTBOL : 0) == 0) {
    size_t at = pos + (size_t)m[2].rm_so;
    size_t after = pos + (size_t)m[2].rm_eo;
    pos = after;
    if (at >= stop) break;
    if (offset_in_quotes(cmd, at)) continue;

    size_t p = at;
    while (p > 0 && (cmd[p - 1] == ' ' || cmd[p - 1] == '\t')) p--;
    bool chained = p >= 2 && cmd[p - 1] == '&' && cmd[p - 2] == '&';
    bool starts = p == 0 || cmd[p - 1] == ';' || cmd[p - 1] == '\n';
    bool in_subshell = false;
    size_t q = p;
    if (!entered && p > 0 && cmd[p - 1] == '(') {
      q = p - 1;
      while (q > 0 && (cmd[q - 1] == ' ' || cmd[q - 1] == '\t')) q--;
      in_subshell = q == 0 || cmd[q - 1] == ';' || cmd[q - 1] == '\n' ||
                    (q >= 2 && cmd[q - 1] == '&' && cmd[q - 2] == '&');
    }

    const char *end;
    char *dir = cd_operand(cmd + after + strspn(cmd + after, " \t"), &end);
    end += strspn(end, " \t");
    bool plain = dir && dir[0] && !strpbrk(dir, "$`\\") && !strstr(dir, "..");
    bool inside = plain && (dir[0] == '/' ? in_scratch(dir)
                                          : entered && (cmd[at] == 'c' || (cmd[at] == 'z' && strncmp(dir, "./", 2) == 0)) && !strchr("-~", dir[0]));
    free(dir);
    ok = inside && cmd[at] != 'p' && (chained || (!entered && (starts || in_subshell))) && strncmp(end, "&&", 2) == 0;

    if (ok && !entered) {
      entered = true;
      stop = and_chain_end(cmd, after);
      if (in_subshell) {
        size_t close = subshell_close(cmd, p - 1);
        if (close < stop) stop = close;
      }
      char *head = xstrdup_n(cmd, in_subshell ? q : at);
      ok = regexec(&redir_re, head, 0, NULL, 0) != 0;
      free(head);
    }
  }

  ok = ok && entered && regexec(&redir_re, cmd + stop, 0, NULL, 0) != 0;
  regfree(&cd_re);
  regfree(&redir_re);
  return ok;
}

static bool writes_only_scratch_from(const StrList *targets, const char *cmd);

static bool writes_only_scratch(const StrList *targets, const char *cmd) {
  if (!nested_dir) return writes_only_scratch_from(targets, cmd);
  Buf from;
  buf_init(&from);
  buf_printf(&from, "cd '%s' && %s", nested_dir, cmd);
  bool ok = writes_only_scratch_from(targets, from.data);
  buf_free(&from);
  return ok;
}

static bool writes_only_scratch_from(const StrList *targets, const char *cmd) {
  bool found = false;
  bool ok = true;

  for (size_t i = 0; i < targets->len; i++) {
    char *target = strip_outer_quotes(targets->items[i]);
    const char *name = target + (target[0] == '$') + (target[0] == '$' && target[1] == '{');
    size_t len = target[0] == '$' ? name_len(name) : 0;
    const char *rest = name + len + (len > 0 && name[len] == '}');
    if (len > 0 && (!*rest || *rest == '/')) {
      char *vname = xstrdup_n(name, len);
      char *raw_val = assigned_value(cmd, vname);
      free(vname);
      if (!raw_val) {
        free(target);
        ok = false;
        break;
      }
      char *val = strip_outer_quotes(raw_val);
      free(raw_val);
      Buf combined;
      buf_init(&combined);
      buf_printf(&combined, "%s%s", val, rest);
      free(val);
      free(target);
      target = buf_take(&combined);
    }
    bool relative = target[0] && !strchr("/~-", target[0]) && !strpbrk(target, "$`");
    bool scratch = in_scratch(target) || (relative && relative_writes_in_scratch(cmd));
    if (strstr(target, "..") != NULL || !scratch) {
      free(target);
      ok = false;
      break;
    }
    free(target);
    found = true;
  }

  return ok && found;
}

static char *resolve_dir(const char *base, const char *raw_path) {
  char *path = strip_outer_quotes(raw_path);
  const char *home = getenv("HOME");
  if (strcmp(path, "~") == 0 || strncmp(path, "~/", 2) == 0) {
    Buf b;
    buf_init(&b);
    buf_printf(&b, "%s%s", home ? home : "", path + 1);
    free(path);
    path = buf_take(&b);
  } else if (strcmp(path, "$HOME") == 0 || strncmp(path, "$HOME/", 6) == 0) {
    Buf b;
    buf_init(&b);
    buf_printf(&b, "%s%s", home ? home : "", path + 5);
    free(path);
    path = buf_take(&b);
  } else if (strchr(path, '$') != NULL || strchr(path, '`') != NULL || strcmp(path, "-") == 0) {
    free(path);
    return xstrdup("");
  } else if (path[0] != '/') {
    if (!base || !base[0]) {
      free(path);
      return xstrdup("");
    }
    Buf b;
    buf_init(&b);
    buf_printf(&b, "%s/%s", base, path);
    free(path);
    path = buf_take(&b);
  }
  char resolved[PATH_MAX];
  char *rp = realpath(path, resolved);
  free(path);
  if (!rp) return xstrdup("");
  struct stat st;
  if (stat(rp, &st) != 0 || !S_ISDIR(st.st_mode)) return xstrdup("");
  return xstrdup(rp);
}

static char *query_zoxide(const char *exclude_dir, char *const *terms, size_t nterms) {
  int pipefd[2];
  if (pipe(pipefd) != 0) return xstrdup("");
  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return xstrdup("");
  }
  if (pid == 0) {
    close(pipefd[0]);
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
    int devnull = open("/dev/null", 2);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      close(devnull);
    }
    char **argv = xmalloc((5 + nterms + 1) * sizeof(char *));
    size_t idx = 0;
    argv[idx++] = "zoxide";
    argv[idx++] = "query";
    argv[idx++] = "--exclude";
    argv[idx++] = (char *)(exclude_dir ? exclude_dir : "");
    argv[idx++] = "--";
    for (size_t i = 0; i < nterms; i++) argv[idx++] = terms[i];
    argv[idx] = NULL;
    execvp("zoxide", argv);
    _exit(127);
  }
  close(pipefd[1]);
  size_t len = 0;
  char *out = read_fd_all(pipefd[0], &len);
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    free(out);
    return xstrdup("");
  }
  while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) out[--len] = '\0';
  return out;
}

static bool in_jj_workspace(const char *start_dir) {
  if (!start_dir || !start_dir[0]) return false;
  char *dir = xstrdup(start_dir);
  size_t len = strlen(dir);
  while (len > 1 && dir[len - 1] == '/') dir[--len] = '\0';
  bool res = false;
  while (dir[0] && strcmp(dir, "/") != 0) {
    Buf p;
    buf_init(&p);
    buf_printf(&p, "%s/.jj", dir);
    struct stat st;
    if (stat(p.data, &st) == 0 && S_ISDIR(st.st_mode)) {
      buf_free(&p);
      res = true;
      break;
    }
    buf_free(&p);
    buf_init(&p);
    buf_printf(&p, "%s/.git", dir);
    if (lstat(p.data, &st) == 0) {
      buf_free(&p);
      res = false;
      break;
    }
    buf_free(&p);
    char *slash = strrchr(dir, '/');
    if (!slash) {
      dir[0] = '\0';
    } else {
      *slash = '\0';
    }
  }
  free(dir);
  return res;
}

static void split_words_ws(const char *s, StrList *words) {
  const char *p = s;
  while (*p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (!*p) break;
    const char *start = p;
    while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;
    strlist_push(words, xstrdup_n(start, (size_t)(p - start)));
  }
}

static bool sed_reads_stdin(const char *seg) {
  regex_t q_re;
  regcomp(&q_re, "'[^']*'|\"[^\"]*\"", REG_EXTENDED);
  Buf masked;
  buf_init(&masked);
  const char *p = seg;
  regmatch_t m[1];
  while (regexec(&q_re, p, 1, m, 0) == 0) {
    buf_put_n(&masked, p, (size_t)m[0].rm_so);
    buf_putc(&masked, 'Q');
    p += m[0].rm_eo;
    if (m[0].rm_eo == 0) break;
  }
  buf_put(&masked, p);
  regfree(&q_re);

  StrList words;
  strlist_init(&words);
  split_words_ws(masked.data ? masked.data : "", &words);
  buf_free(&masked);

  bool skip = false;
  int operands = 0;
  int explicit_expr = 0;
  for (size_t i = 1; i < words.len; i++) {
    const char *w = words.items[i];
    if (skip) {
      skip = false;
      continue;
    }
    if (strcmp(w, "-e") == 0 || strcmp(w, "-f") == 0) {
      explicit_expr = 1;
      skip = true;
    } else if (strncmp(w, "--expression=", 13) == 0 || strncmp(w, "--file=", 7) == 0) {
      explicit_expr = 1;
    } else if (w[0] == '-' || strchr(w, '>') != NULL || strchr(w, '<') != NULL) {
    } else {
      operands++;
    }
  }
  strlist_free(&words);
  return operands <= (1 - explicit_expr);
}

static bool read_too_long(const char *seg, const char *cmd_no_hd, const char *work_dir, char **long_file, long *long_lines) {
  const char *hit = strstr(cmd_no_hd, seg);
  const char *rest = hit ? (hit + strlen(seg)) : cmd_no_hd;
  while (*rest && (isspace((unsigned char)*rest) || *rest == ')')) rest++;
  if (rest[0] == '|' && rest[1] != '|') return false;
  size_t slen = strlen(seg);
  if (seg_has_unquoted_redir(seg, slen)) return false;

  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  bool found = false;
  const char *home = getenv("HOME");
  long max_lines = parse_max_lines();

  if (split_tokens_q(seg, slen, &raws, &vals)) {
    for (size_t i = 1; i < vals.len; i++) {
      const char *v = vals.items[i];
      if (strncmp(v, "-r", 2) == 0 || strncmp(v, "--line-range", 12) == 0) {
        found = false;
        break;
      }
      if (strcmp(vals.items[0], "bat") == 0 && is_bat_valued_flag(v)) {
        i++;
        continue;
      }
      if (v[0] == '-') continue;
      if (raw_has_dynamic_expansion(raws.items[i]) || strchr(v, '*') || strchr(v, '?')) continue;
      char *full = expand_shell_path(work_dir, v, home);
      long n = count_file_lines(full);
      free(full);
      if (n > max_lines) {
        *long_file = xstrdup(raws.items[i]);
        *long_lines = n;
        found = true;
        break;
      }
    }
  }
  strlist_free(&raws);
  strlist_free(&vals);
  return found;
}

static char *plain_cat_target(const char *seg, const char *cmd_no_hd, const char *work_dir) {
  const char *hit = strstr(cmd_no_hd, seg);
  const char *rest = hit ? (hit + strlen(seg)) : cmd_no_hd;
  while (*rest && (isspace((unsigned char)*rest) || *rest == ')')) rest++;
  if (rest[0] == '|' && rest[1] != '|') return NULL;
  size_t slen = strlen(seg);
  if (seg_has_unquoted_redir(seg, slen)) return NULL;

  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  char *target = NULL;
  const char *home = getenv("HOME");

  if (split_tokens_q(seg, slen, &raws, &vals)) {
    for (size_t i = 1; i < vals.len && target == NULL; i++) {
      const char *v = vals.items[i];
      if (strncmp(v, "-r", 2) == 0 || strncmp(v, "--line-range", 12) == 0) break;
      if (v[0] == '-') continue;
      if (raw_has_dynamic_expansion(raws.items[i])) continue;
      if (strchr(v, '*') || strchr(v, '?')) {
        target = xstrdup(raws.items[i]);
        break;
      }
      char *full = expand_shell_path(work_dir, v, home);
      if (count_file_lines(full) >= 0) target = xstrdup(raws.items[i]);
      free(full);
    }
  }
  strlist_free(&raws);
  strlist_free(&vals);
  return target;
}

static bool match_exact_re(const char *s, const char *pat) {
  regex_t re;
  if (regcomp(&re, pat, REG_EXTENDED | REG_NOSUB) != 0) return false;
  bool ok = regexec(&re, s, 0, NULL, 0) == 0;
  regfree(&re);
  return ok;
}

static bool git_words_name_scratch(const StrList *words) {
  for (size_t i = 1; i < words->len; i++) {
    if (strstr(words->items[i], "..") == NULL &&
        match_exact_re(words->items[i], "^['\"]?((/private)?/tmp/claude-[0-9]+/|.*/scratchpad(/|['\"]?$))")) {
      return true;
    }
  }
  return false;
}

static bool git_words_have(const StrList *words, size_t from, const char *flag) {
  for (size_t i = from; i < words->len; i++) {
    if (strcmp(words->items[i], flag) == 0) return true;
  }
  return false;
}

enum RepoKind { REPO_NONE, REPO_GIT, REPO_JJ, REPO_GIT_WORKTREE };

static enum RepoKind repo_kind(const char *start_dir, char **root_out) {
  *root_out = NULL;
  if (!start_dir || !start_dir[0]) return REPO_NONE;
  char *dir = xstrdup(start_dir);
  size_t len = strlen(dir);
  while (len > 1 && dir[len - 1] == '/') dir[--len] = '\0';
  enum RepoKind kind = REPO_NONE;
  while (dir[0] && strcmp(dir, "/") != 0) {
    struct stat st;
    Buf p;
    buf_init(&p);
    buf_printf(&p, "%s/.jj", dir);
    bool has_jj = stat(p.data, &st) == 0 && S_ISDIR(st.st_mode);
    buf_free(&p);
    if (has_jj) {
      kind = REPO_JJ;
      break;
    }
    buf_init(&p);
    buf_printf(&p, "%s/.git", dir);
    int git_rc = lstat(p.data, &st);
    buf_free(&p);
    if (git_rc == 0) {
      kind = S_ISDIR(st.st_mode) ? REPO_GIT : REPO_GIT_WORKTREE;
      break;
    }
    char *slash = strrchr(dir, '/');
    if (!slash) break;
    if (slash == dir) {
      dir[1] = '\0';
    } else {
      *slash = '\0';
    }
  }
  if (kind == REPO_NONE) {
    free(dir);
  } else {
    *root_out = dir;
  }
  return kind;
}

static char *jj_route_git_init(const StrList *w, size_t i, const char *cdir, Buf *why) {
  const char *dest = NULL;
  for (size_t k = i + 1; k < w->len; k++) {
    const char *a = w->items[k];
    if (strcmp(a, "-q") == 0 || strcmp(a, "--quiet") == 0 || strncmp(a, "--initial-branch=", 17) == 0) continue;
    if ((strcmp(a, "-b") == 0 || strcmp(a, "--initial-branch") == 0) && k + 1 < w->len) {
      k++;
      continue;
    }
    if (a[0] == '-' || dest) return NULL;
    dest = a;
  }
  if (git_words_name_scratch(w)) return NULL;
  Buf b;
  buf_init(&b);
  buf_put(&b, "jj git init --colocate");
  if (cdir && dest && dest[0] != '/') {
    buf_printf(&b, " %s/%s", cdir, dest);
  } else if (dest) {
    buf_printf(&b, " %s", dest);
  } else if (cdir) {
    buf_printf(&b, " %s", cdir);
  }
  buf_put(why, "git init -> jj git init --colocate");
  return buf_take(&b);
}

static char *jj_route_git_worktree_add(const StrList *w, size_t i, const char *cdir, const char *cwd,
                                       bool at_start, Buf *why) {
  const char *branch = NULL, *path = NULL, *rev = NULL;
  for (size_t k = i + 2; k < w->len; k++) {
    const char *a = w->items[k];
    if (strcmp(a, "-q") == 0 || strcmp(a, "--quiet") == 0) continue;
    if ((strcmp(a, "-b") == 0 || strcmp(a, "-B") == 0) && k + 1 < w->len) {
      branch = w->items[++k];
      continue;
    }
    if (a[0] == '-') return NULL;
    if (!path) {
      path = a;
    } else if (!rev) {
      rev = a;
    } else {
      return NULL;
    }
  }
  if (!path || strchr(path, '$') || git_words_name_scratch(w)) return NULL;
  const char *rel_base = at_start ? cwd : NULL;
  char *base = resolve_dir(rel_base, cdir ? cdir : ".");
  if (!base[0]) {
    free(base);
    return NULL;
  }
  char *root = NULL;
  enum RepoKind kind = repo_kind(base, &root);
  if (kind != REPO_GIT && kind != REPO_JJ) {
    free(base);
    free(root);
    return NULL;
  }
  const char *name = branch;
  if (!name) {
    const char *slash = strrchr(path, '/');
    name = slash ? slash + 1 : path;
  }
  Buf b;
  buf_init(&b);
  if (kind == REPO_GIT) buf_printf(&b, "jj git init --colocate %s && ", root);
  buf_printf(&b, "jj -R %s workspace add --name %s", root, name);
  if (rev) buf_printf(&b, " -r %s", rev);
  if (path[0] == '/') {
    buf_printf(&b, " %s", path);
  } else {
    buf_printf(&b, " %s/%s", base, path);
  }
  if (branch) {
    buf_printf(why, "git worktree add -> jj workspace add, open its PR with 'jj pr %s'", branch);
  } else {
    buf_put(why, "git worktree add -> jj workspace add");
  }
  free(base);
  free(root);
  return buf_take(&b);
}

static char *jj_route_git(const char *seg, const char *cwd, bool at_start, Buf *why) {
  if (strpbrk(seg, "'\"\\`")) return NULL;
  StrList w;
  strlist_init(&w);
  const char *p = seg;
  while (*p) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    const char *s = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    strlist_push(&w, xstrdup_n(s, (size_t)(p - s)));
  }
  size_t i = 1;
  const char *cdir = NULL;
  if (i + 1 < w.len && strcmp(w.items[i], "-C") == 0) {
    cdir = w.items[i + 1];
    i += 2;
  }
  char *out = NULL;
  if (i < w.len && strcmp(w.items[i], "init") == 0) {
    out = jj_route_git_init(&w, i, cdir, why);
  } else if (i + 1 < w.len && strcmp(w.items[i], "worktree") == 0 && strcmp(w.items[i + 1], "add") == 0) {
    out = jj_route_git_worktree_add(&w, i, cdir, cwd, at_start, why);
  }
  strlist_free(&w);
  return out;
}

static const char *shell_basename(void) {
  const char *sh = getenv("SHELL");
  if (!sh || !sh[0]) return "";
  const char *sl = strrchr(sh, '/');
  return sl ? sl + 1 : sh;
}

static bool is_python_or_env_mgr(const char *w) {
  static const char *const managers[] = { "pip", "pip3", "virtualenv", "pipenv", "poetry", NULL };
  if (str_in(w, managers) || (strncmp(w, "pip3.", 5) == 0 && isdigit((unsigned char)w[5]))) return true;
  for (const char *p = w; p; p = strchr(p, '/')) {
    if (*p == '/') p++;
    if (strncmp(p, "python", 6) != 0) continue;
    const char *v = p + 6;
    if (*v == '2' || *v == '3') {
      v++;
      if (v[0] == '.' && isdigit((unsigned char)v[1])) return true;
    }
    if (!*v) return true;
  }
  return false;
}

static char *replace_span(const char *s, regoff_t so, regoff_t eo, const char *repl) {
  Buf b;
  buf_init(&b);
  buf_put_n(&b, s, (size_t)so);
  buf_put(&b, repl);
  buf_put(&b, s + eo);
  return buf_take(&b);
}

static bool offset_in_quotes(const char *s, size_t pos) {
  bool in_sq = false;
  bool in_dq = false;
  bool sq_esc = false;
  for (size_t i = 0; i < pos && s[i]; i++) {
    char c = s[i];
    if (in_sq) {
      if (sq_esc && c == '\\' && i + 1 < pos) {
        i++;
      } else if (c == '\'') {
        in_sq = false;
        sq_esc = false;
      }
    } else if (in_dq) {
      if (c == '\\' && i + 1 < pos) {
        i++;
      } else if (c == '"') {
        in_dq = false;
      }
    } else if (c == '\\' && i + 1 < pos) {
      i++;
    } else if (c == '$' && i + 1 < pos && s[i + 1] == '\'') {
      in_sq = true;
      sq_esc = true;
      i++;
    } else if (c == '\'') {
      in_sq = true;
      sq_esc = false;
    } else if (c == '"') {
      in_dq = true;
    }
  }
  return in_sq || in_dq;
}

static void sh_quote_into(Buf *b, const char *s) {
  bool bare = s[0] != '\0';
  for (const char *p = s; *p && bare; p++) {
    if (!isalnum((unsigned char)*p) && strchr("_./:=@%,+-", *p) == NULL) bare = false;
  }
  if (bare) {
    buf_put(b, s);
    return;
  }
  buf_putc(b, '\'');
  for (const char *p = s; *p; p++) {
    if (*p == '\'') buf_put(b, "'\\''");
    else buf_putc(b, *p);
  }
  buf_putc(b, '\'');
}

static char *sh_quote(const char *s) {
  Buf b;
  buf_init(&b);
  sh_quote_into(&b, s);
  return buf_take(&b);
}

static bool tok_is_redirect(const char *raw) {
  size_t i = 0;
  while (isdigit((unsigned char)raw[i])) i++;
  return raw[i] == '>' || raw[i] == '<';
}

static bool tok_is_bare_redirect(const char *raw) {
  if (!tok_is_redirect(raw)) return false;
  size_t n = strlen(raw);
  return n > 0 && (raw[n - 1] == '>' || raw[n - 1] == '<' || raw[n - 1] == '&');
}

/* grep's default basic regex and bgrep's extended regex differ in exactly these
   metacharacters: escaped they are operators in BRE and literals in ERE, bare
   the other way round. Returns NULL when no faithful translation exists. */
static char *bre_to_ere(const char *p) {
  static const char *flip = "|(){}+?";
  Buf b;
  buf_init(&b);
  while (*p) {
    if (*p == '[') {
      buf_putc(&b, *p++);
      if (*p == '^') buf_putc(&b, *p++);
      if (*p == ']') buf_putc(&b, *p++);
      while (*p && *p != ']') {
        if (*p == '[' && (p[1] == ':' || p[1] == '.' || p[1] == '=')) {
          char kind = p[1];
          buf_put_n(&b, p, 2);
          p += 2;
          while (*p && !(*p == kind && p[1] == ']')) buf_putc(&b, *p++);
          if (*p) {
            buf_put_n(&b, p, 2);
            p += 2;
          }
        } else {
          buf_putc(&b, *p++);
        }
      }
      if (*p == ']') buf_putc(&b, *p++);
      continue;
    }
    if (*p == '\\' && p[1]) {
      char c = p[1];
      if (c >= '1' && c <= '9') {
        buf_free(&b);
        return NULL;
      }
      if (strchr(flip, c) != NULL) {
        buf_putc(&b, c);
      } else if (c == '<' || c == '>') {
        buf_put(&b, "\\b");
      } else {
        buf_putc(&b, '\\');
        buf_putc(&b, c);
      }
      p += 2;
      continue;
    }
    if (strchr(flip, *p) != NULL) {
      buf_putc(&b, '\\');
      buf_putc(&b, *p++);
      continue;
    }
    buf_putc(&b, *p++);
  }
  return buf_take(&b);
}

/* Quote-aware whitespace split, keeping the verbatim slice beside the unquoted
   value. Returns false on an unterminated quote. */
static bool split_tokens_q(const char *s, size_t len, StrList *raws, StrList *vals) {
  size_t i = 0;
  while (i < len) {
    while (i < len && isspace((unsigned char)s[i])) i++;
    if (i >= len) break;
    size_t start = i;
    Buf v;
    buf_init(&v);
    bool ok = true;
    while (i < len && !isspace((unsigned char)s[i])) {
      char c = s[i];
      if (c == '\'') {
        i++;
        while (i < len && s[i] != '\'') buf_putc(&v, s[i++]);
        if (i >= len) {
          ok = false;
          break;
        }
        i++;
      } else if (c == '"') {
        i++;
        while (i < len && s[i] != '"') {
          /* In double quotes a backslash escapes only these; before anything
             else, grep receives the backslash itself. */
          if (s[i] == '\\' && i + 1 < len && strchr("$`\"\\\n", s[i + 1]) != NULL) i++;
          buf_putc(&v, s[i++]);
        }
        if (i >= len) {
          ok = false;
          break;
        }
        i++;
      } else if (c == '\\' && i + 1 < len) {
        i++;
        buf_putc(&v, s[i++]);
      } else {
        buf_putc(&v, c);
        i++;
      }
    }
    if (!ok) {
      buf_free(&v);
      return false;
    }
    strlist_push(raws, xstrdup_n(s + start, i - start));
    strlist_push(vals, buf_take(&v));
  }
  return true;
}

static bool has_substitution(const char *s, size_t len) {
  bool in_sq = false;
  bool in_dq = false;
  for (size_t i = 0; i < len; i++) {
    char c = s[i];
    if (in_sq) {
      if (c == '\'') in_sq = false;
      continue;
    }
    if (c == '\\') {
      i++;
      continue;
    }
    if (c == '`') return true;
    if (c == '$' && i + 1 < len && s[i + 1] == '(') return true;
    if (c == '"') {
      in_dq = !in_dq;
      continue;
    }
    if (in_dq) continue;
    if (c == '\'') in_sq = true;
    else if ((c == '<' || c == '>') && i + 1 < len && s[i + 1] == '(') return true;
  }
  return false;
}

/* Translates one recursive grep segment into the bgrep that runs the same
   search. Returns NULL when the segment is not a recursive grep or when some
   flag or pattern has no faithful bgrep form, which leaves the command alone
   rather than running a different search than the one that was asked for. */
static char *grep_seg_to_bgrep(const char *seg, size_t len, bool *recursive_out) {
  StrList raws, vals, extra, skip_dirs, operands, tail;
  strlist_init(&raws);
  strlist_init(&vals);
  strlist_init(&extra);
  strlist_init(&skip_dirs);
  strlist_init(&operands);
  strlist_init(&tail);
  char *out = NULL;
  char *pat_ere = NULL;
  if (recursive_out) *recursive_out = false;

  if (has_substitution(seg, len)) goto done;
  if (!split_tokens_q(seg, len, &raws, &vals)) goto done;
  size_t n = raws.len;
  size_t i = 0;
  while (i < n && is_assignment(vals.items[i])) i++;
  if (i >= n) goto done;

  const char *prog = vals.items[i];
  bool fixed = strcmp(prog, "fgrep") == 0;
  bool ere = strcmp(prog, "egrep") == 0;
  if (!fixed && !ere && strcmp(prog, "grep") != 0) goto done;
  size_t prog_idx = i++;

  bool recursive = false;
  bool bail = false;
  bool end_opts = false;
  bool pat_from_e = false;
  char cluster[24];
  size_t nc = 0;
  const char *pat_val = NULL;
  const char *pat_raw = NULL;

  for (; i < n && !bail; i++) {
    const char *v = vals.items[i];
    const char *raw = raws.items[i];
    if (!end_opts && strcmp(v, "--") == 0) {
      end_opts = true;
      continue;
    }
    if (tok_is_redirect(raw)) {
      strlist_push(&tail, xstrdup(raw));
      if (tok_is_bare_redirect(raw) && i + 1 < n) strlist_push(&tail, xstrdup(raws.items[++i]));
      continue;
    }
    if (!end_opts && v[0] == '-' && v[1] == '-') {
      const char *eq = strchr(v, '=');
      size_t nlen = eq ? (size_t)(eq - v) : strlen(v);
      const char *arg = eq ? eq + 1 : NULL;
      if (nlen == 9 && strncmp(v, "--include", 9) == 0 && arg) {
        strlist_push(&extra, xstrdup("-g"));
        strlist_push(&extra, sh_quote(arg));
      } else if (nlen == 9 && strncmp(v, "--exclude", 9) == 0 && arg) {
        Buf g;
        buf_init(&g);
        buf_putc(&g, '!');
        buf_put(&g, arg);
        char *neg = buf_take(&g);
        strlist_push(&extra, xstrdup("-g"));
        strlist_push(&extra, sh_quote(neg));
        free(neg);
      } else if (nlen == 13 && strncmp(v, "--exclude-dir", 13) == 0 && arg) {
        size_t dlen = strlen(arg);
        while (dlen > 0 && arg[dlen - 1] == '/') dlen--;
        if (dlen == 0 || memchr(arg, '/', dlen) != NULL) {
          bail = true;
          continue;
        }
        Buf g;
        buf_init(&g);
        buf_putc(&g, '!');
        buf_put_n(&g, arg, dlen);
        buf_putc(&g, '/');
        strlist_push(&skip_dirs, xstrdup("-g"));
        strlist_push(&skip_dirs, sh_quote(g.data));
        buf_free(&g);
      } else if (nlen == 11 && strncmp(v, "--recursive", 11) == 0) {
        recursive = true;
      } else if (nlen == 23 && strncmp(v, "--dereference-recursive", 23) == 0) {
        recursive = true;
        strlist_push(&extra, xstrdup("-L"));
      } else if (nlen == 7 && strncmp(v, "--color", 7) == 0) {
        continue;
      } else {
        bail = true;
      }
      continue;
    }
    if (!end_opts && v[0] == '-' && v[1]) {
      for (size_t k = 1; v[k] && !bail; k++) {
        char c = v[k];
        if (c == 'r' || c == 'R') {
          recursive = true;
          if (c == 'R') strlist_push(&extra, xstrdup("-L"));
          continue;
        }
        if (c == 'E') {
          ere = true;
          continue;
        }
        if (strchr("nilcwvoqHaF", c) != NULL) {
          if (c == 'F') fixed = true;
          if (memchr(cluster, c, nc) == NULL && nc < sizeof cluster - 1) cluster[nc++] = c;
          continue;
        }
        if (c == 'I') continue;
        if (c == 's') {
          strlist_push(&extra, xstrdup("--no-messages"));
          continue;
        }
        if (c == 'h') {
          strlist_push(&extra, xstrdup("--no-filename"));
          continue;
        }
        if (c == 'L') {
          strlist_push(&extra, xstrdup("--files-without-match"));
          continue;
        }
        if (strchr("efmABC", c) != NULL) {
          const char *aval = NULL;
          const char *araw = NULL;
          if (v[k + 1]) {
            aval = v + k + 1;
          } else if (i + 1 < n) {
            i++;
            aval = vals.items[i];
            araw = raws.items[i];
          } else {
            bail = true;
            break;
          }
          if (c == 'e') {
            if (pat_val) {
              bail = true;
              break;
            }
            pat_val = aval;
            pat_raw = araw;
            pat_from_e = true;
          } else {
            char fl[3] = { '-', c, '\0' };
            strlist_push(&extra, xstrdup(fl));
            strlist_push(&extra, araw ? xstrdup(araw) : sh_quote(aval));
          }
          break;
        }
        bail = true;
      }
      continue;
    }
    if (!pat_val) {
      pat_val = v;
      pat_raw = raw;
    } else {
      strlist_push(&operands, xstrdup(raw));
    }
  }

  if (recursive_out) *recursive_out = recursive;
  if (bail || !recursive || !pat_val) goto done;
  if (pat_raw && strncmp(pat_raw, "$'", 2) == 0) goto done;
  if (pat_val[0] == '-') pat_from_e = true;

  if (fixed || ere) {
    pat_ere = xstrdup(pat_val);
  } else {
    pat_ere = bre_to_ere(pat_val);
    if (!pat_ere) goto done;
  }

  Buf o;
  buf_init(&o);
  for (size_t k = 0; k < prog_idx; k++) {
    buf_put(&o, raws.items[k]);
    buf_putc(&o, ' ');
  }
  buf_put(&o, "bgrep");
  if (nc) {
    buf_put(&o, " -");
    buf_put_n(&o, cluster, nc);
  }
  for (size_t k = 0; k < extra.len; k++) {
    buf_putc(&o, ' ');
    buf_put(&o, extra.items[k]);
  }
  for (size_t k = 0; k < skip_dirs.len; k++) {
    buf_putc(&o, ' ');
    buf_put(&o, skip_dirs.items[k]);
  }
  if (pat_from_e) buf_put(&o, " -e");
  buf_putc(&o, ' ');
  if (pat_raw && strcmp(pat_ere, pat_val) == 0) buf_put(&o, pat_raw);
  else sh_quote_into(&o, pat_ere);
  for (size_t k = 0; k < operands.len; k++) {
    buf_putc(&o, ' ');
    buf_put(&o, operands.items[k]);
  }
  for (size_t k = 0; k < tail.len; k++) {
    buf_putc(&o, ' ');
    buf_put(&o, tail.items[k]);
  }
  out = buf_take(&o);

done:
  free(pat_ere);
  strlist_free(&raws);
  strlist_free(&vals);
  strlist_free(&extra);
  strlist_free(&skip_dirs);
  strlist_free(&operands);
  strlist_free(&tail);
  return out;
}

typedef char *(*SegRewriter)(const char *cmd, size_t start, size_t *end);

static bool bgrep_prints(const char *seg) {
  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  bool prints = split_tokens_q(seg, strlen(seg), &raws, &vals);
  bool after_prog = false;
  for (size_t i = 0; prints && i < raws.len; i++) {
    const char *raw = raws.items[i];
    if (after_prog && raw[0] == '-' && raw[1] != '-' && strchr(raw, 'q')) prints = false;
    if (raw[0] == '>' || strncmp(raw, "1>", 2) == 0) prints = false;
    after_prog = strcmp(vals.items[i], "bgrep") == 0;
  }
  strlist_free(&raws);
  strlist_free(&vals);
  return prints;
}

static bool grep_keeps_no_match = false;

static char *rewrite_grep_at(const char *cmd, size_t start, size_t *end) {
  char *repl = grep_seg_to_bgrep(cmd + start, *end - start, NULL);
  if (!repl || !grep_keeps_no_match) return repl;
  if (cmd[*end + strspn(cmd + *end, " \t\r\n")] != '\0' || !bgrep_prints(repl)) return repl;
  Buf out;
  buf_init(&out);
  buf_printf(&out, "%s | grep -a ''", repl);
  free(repl);
  return buf_take(&out);
}

static size_t segment_end(const char *cmd, size_t start) {
  size_t j = start;
  bool in_sq = false;
  bool in_dq = false;
  for (; cmd[j]; j++) {
    char d = cmd[j];
    if (in_sq) {
      if (d == '\'') in_sq = false;
    } else if (d == '\\' && cmd[j + 1]) {
      j++;
    } else if (in_dq) {
      if (d == '"') in_dq = false;
    } else if (d == '\'') {
      in_sq = true;
    } else if (d == '"') {
      in_dq = true;
    } else if (strchr(";|&)\n", d) != NULL) {
      break;
    }
  }
  while (j > start && isspace((unsigned char)cmd[j - 1])) j--;
  return j;
}

static bool str_in(const char *s, const char *const *set) {
  for (; *set; set++) {
    if (strcmp(s, *set) == 0) return true;
  }
  return false;
}

enum FlagFix { FLAG_KEEP, FLAG_CHANGED, FLAG_AMBIGUOUS };

static bool names_encoding(const char *s) {
  static const char *const starts[] = { "utf", "iso-", "iso_", "windows-", "latin", "gbk", "gb18030", "gb2312", "big5",
                                        "euc-", "shift", "sjis", "koi8", "macintosh", "x-", NULL };
  if (strcasecmp(s, "auto") == 0 || strcasecmp(s, "none") == 0 || strcasecmp(s, "ascii") == 0) return true;
  if (s[strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_")] != '\0') return false;
  for (size_t i = 0; starts[i]; i++) {
    if (strncasecmp(s, starts[i], strlen(starts[i])) == 0) return true;
  }
  return false;
}

static bool is_replacement_template(const char *s) {
  if (!s[0]) return true;
  for (; (s = strchr(s, '$')) != NULL; s++) {
    if (s[1] == '{' || isdigit((unsigned char)s[1])) return true;
  }
  return false;
}

static bool reads_as_grep_flags(const char *s) {
  s += strspn(s, "nilcwvoqHaFsLhIEPuUxNSrR");
  if (*s && strchr("ABCm", *s)) {
    s++;
    s += strspn(s, "0123456789");
  } else if (*s && strchr("efgtT", *s)) {
    s++;
  }
  return *s == '\0';
}

static enum FlagFix fix_bgrep_cluster(const char *v, const char *next, StrList *out, bool *takes_next) {
  static const char *const takes_value = "ABCmefgtTjdMrE";
  Buf letters;
  buf_init(&letters);
  bool grep_style = strchr(v, 'R') != NULL;
  enum FlagFix verdict = FLAG_KEEP;
  *takes_next = false;
  for (size_t k = 1; v[k]; k++) {
    char c = v[k];
    const char *rest = v + k + 1;
    if (c == 'r') {
      if (rest[0] ? !reads_as_grep_flags(rest) : next && is_replacement_template(next)) goto keep;
      if (!rest[0] && next && !(next[0] == '-' && next[1])) {
        verdict = FLAG_AMBIGUOUS;
        goto done;
      }
      grep_style = true;
    } else if (c == 'E') {
      if (names_encoding(rest[0] ? rest : next ? next : "")) goto keep;
      grep_style = true;
    } else if (strchr(takes_value, c)) {
      break;
    }
  }
  if (!grep_style) goto keep;
  verdict = FLAG_CHANGED;
  for (size_t k = 1; v[k]; k++) {
    char c = v[k];
    if (c == 'r' || c == 'E' || c == 'I') continue;
    if (c == 'R') strlist_push_unique(out, "-L");
    else if (c == 'h') strlist_push_unique(out, "--no-filename");
    else if (c == 's') strlist_push_unique(out, "--no-messages");
    else if (c == 'L') strlist_push_unique(out, "--files-without-match");
    else if (strchr(takes_value, c)) {
      buf_put(&letters, v + k);
      *takes_next = v[k + 1] == '\0';
      break;
    } else {
      buf_putc(&letters, c);
    }
  }
  if (letters.len) {
    Buf joined;
    buf_init(&joined);
    buf_printf(&joined, "-%s", letters.data);
    strlist_push(out, buf_take(&joined));
  }
  goto done;

keep:
  for (size_t k = 1; v[k]; k++) {
    if (!strchr(takes_value, v[k])) continue;
    *takes_next = v[k + 1] == '\0';
    break;
  }
done:
  buf_free(&letters);
  return verdict;
}

static size_t bgrep_word_index(const StrList *vals) {
  static const char *const runners[] = { "xargs", "timeout", "command", "time", "nice", "nohup", "env", NULL };
  static const char *const keywords[] = { "do", "then", "else", "elif", "if", "while", "until", "!", "{", NULL };
  size_t i = 0;
  while (i < vals->len && (str_in(vals->items[i], keywords) || is_assignment(vals->items[i]))) i++;
  if (i < vals->len && str_in(vals->items[i], runners)) {
    while (i < vals->len && strcmp(vals->items[i], "bgrep") != 0) i++;
  }
  return i < vals->len && strcmp(vals->items[i], "bgrep") == 0 ? i : vals->len;
}

static const char *grep_glob_flag(const char *v, const char **value) {
  static const char *const names[] = { "--include", "--exclude-dir", "--exclude", NULL };
  for (size_t i = 0; names[i]; i++) {
    size_t n = strlen(names[i]);
    if (strncmp(v, names[i], n) != 0 || (v[n] != '\0' && v[n] != '=')) continue;
    *value = v[n] == '=' ? v + n + 1 : NULL;
    return names[i];
  }
  return NULL;
}

static char *fix_bgrep_flags(const char *seg, size_t len, bool *ambiguous) {
  static const char *const long_values[] = {
    "--regexp", "--file", "--engine", "--max-count", "--threads", "--sort", "--sortr", "--max-depth", "--maxdepth",
    "--max-filesize", "--glob", "--iglob", "--ignore-file", "--type", "--type-not", "--type-add", "--type-clear",
    "--encoding", "--replace", "--path-separator", "--max-columns", "--after-context", "--before-context", "--context",
    "--context-separator", "--color", "--field-match-separator", "--field-context-separator", "--hyperlink-format", NULL
  };
  StrList raws, vals, dirs;
  strlist_init(&raws);
  strlist_init(&vals);
  strlist_init(&dirs);
  Buf out;
  buf_init(&out);
  bool changed = false;
  size_t pos = 0;
  size_t dirs_at = 0;
  if (ambiguous) *ambiguous = false;
  if (!split_tokens_q(seg, len, &raws, &vals)) goto done;
  size_t prog = bgrep_word_index(&vals);
  if (prog >= vals.len) goto done;

  bool skip_value = false;
  for (size_t i = 0; i < raws.len; i++) {
    const char *raw = raws.items[i];
    const char *v = vals.items[i];
    const char *next = i + 1 < vals.len && !tok_is_redirect(raws.items[i + 1]) ? vals.items[i + 1] : NULL;
    size_t gap = pos;
    while (pos < len && isspace((unsigned char)seg[pos])) pos++;
    size_t rawlen = strlen(raw);
    StrList repl;
    strlist_init(&repl);
    bool replaced = false;
    bool stop = false;
    if (i > prog && has_substitution(raw, rawlen)) {
      stop = true;
    } else if (i <= prog || skip_value) {
      skip_value = false;
    } else if (strcmp(v, "--") == 0) {
      stop = true;
    } else if (v[0] == '-' && v[1] == '-') {
      const char *value = NULL;
      const char *name = grep_glob_flag(v, &value);
      if (name) {
        const char *value_raw = value ? raw : next ? raws.items[i + 1] : "$";
        bool joined = value != NULL;
        if (!value) value = next;
        size_t vlen = value ? strlen(value) : 0;
        bool is_dir = strcmp(name, "--exclude-dir") == 0;
        while (is_dir && vlen > 0 && value[vlen - 1] == '/') vlen--;
        if (vlen > 0 && !strpbrk(value_raw, "$\x60") && !(is_dir && memchr(value, '/', vlen))) {
          Buf g;
          buf_init(&g);
          if (strcmp(name, "--include") != 0) buf_putc(&g, '!');
          buf_put_n(&g, value, vlen);
          if (is_dir) buf_putc(&g, '/');
          StrList *to = is_dir ? &dirs : &repl;
          strlist_push(to, xstrdup("-g"));
          strlist_push(to, sh_quote(g.data));
          buf_free(&g);
          replaced = true;
        }
        if (!joined && !replaced) skip_value = true;
        if (!joined && replaced) {
          size_t at = pos + rawlen;
          while (at < len && isspace((unsigned char)seg[at])) at++;
          rawlen = at + strlen(raws.items[i + 1]) - pos;
          i++;
        }
      } else if (str_in(v, long_values)) {
        skip_value = true;
      }
    } else if (v[0] == '-' && v[1]) {
      enum FlagFix fix = fix_bgrep_cluster(v, next, &repl, &skip_value);
      if (fix == FLAG_AMBIGUOUS) {
        if (ambiguous) *ambiguous = true;
        changed = false;
        strlist_free(&repl);
        goto done;
      }
      replaced = fix == FLAG_CHANGED;
    }

    if (replaced) {
      changed = true;
      for (size_t k = 0; k < repl.len; k++) buf_printf(&out, " %s", repl.items[k]);
      if (v[1] == '-') dirs_at = out.len;
    } else {
      buf_put_n(&out, seg + gap, pos - gap + rawlen);
    }
    pos += rawlen;
    strlist_free(&repl);
    if (stop) break;
  }
  if (changed) {
    buf_put_n(&out, seg + pos, len - pos);
    if (dirs.len) {
      Buf with_dirs;
      buf_init(&with_dirs);
      buf_put_n(&with_dirs, out.data, dirs_at);
      for (size_t k = 0; k < dirs.len; k++) buf_printf(&with_dirs, " %s", dirs.items[k]);
      buf_put(&with_dirs, out.data + dirs_at);
      buf_free(&out);
      out = with_dirs;
    }
  }

done:
  strlist_free(&raws);
  strlist_free(&vals);
  strlist_free(&dirs);
  if (!changed) {
    buf_free(&out);
    return NULL;
  }
  return buf_take(&out);
}

static char *rewrite_bgrep_flags_at(const char *cmd, size_t start, size_t *end) {
  return fix_bgrep_flags(cmd + start, *end - start, NULL);
}

static const char *curl_short_name(char c) {
  switch (c) {
    case 's': return "silent";
    case 'S': return "show-error";
    case 'L': return "location";
    case 'N': return "no-buffer";
    case '#': return "progress-bar";
    case 'f': return "fail";
    case 'k': return "insecure";
    case 'I': return "head";
    case 'i': return "include";
    case 'v': return "verbose";
    case 'X': return "request";
    case 'H': return "header";
    case 'd': return "data";
    case 'u': return "user";
    case 'o': return "output";
    case 'm': return "max-time";
    case 'A': return "user-agent";
    default: return NULL;
  }
}

static char *curl_seg_to_ax(const char *seg, size_t len) {
  static const char *const dropped[] = { "silent", "show-error", "location", "no-buffer", "progress-bar",
                                         "compressed", "no-progress-meter", "tlsv1.2", "tlsv1.3", NULL };
  static const char *const dropped_with_value[] = { "connect-timeout", "proto", NULL };
  static const char *const report[] = { "head", "include", "verbose", NULL };
  static const char *const valued[] = { "request", "header", "data", "data-raw", "data-binary", "user",
                                        "output", "max-time", "user-agent", NULL };
  StrList raws, vals, flags, tail;
  strlist_init(&raws);
  strlist_init(&vals);
  strlist_init(&flags);
  strlist_init(&tail);
  char *out = NULL;
  char *url = NULL;
  bool body = true;
  bool saved = false;
  bool timed = false;
  bool has_data = false;

  if (has_substitution(seg, len) || !split_tokens_q(seg, len, &raws, &vals)) goto done;
  size_t n = raws.len;
  size_t prog = 0;
  while (prog < n && is_assignment(vals.items[prog])) prog++;
  if (prog >= n || strcmp(base_name(vals.items[prog]), "curl") != 0) goto done;

  for (size_t i = prog + 1; i < n; i++) {
    const char *v = vals.items[i];
    const char *raw = raws.items[i];
    if (tok_is_redirect(raw)) {
      strlist_push(&tail, xstrdup(raw));
      if (tok_is_bare_redirect(raw) && i + 1 < n) strlist_push(&tail, xstrdup(raws.items[++i]));
      continue;
    }
    if (v[0] != '-' || !v[1]) {
      if (url || !v[0] || strchr(v, '[') || (strchr(v, '{') && !strstr(v, "${"))) goto done;
      if (strstr(v, "://") || strchr(v, '$')) {
        url = xstrdup(raw);
      } else {
        Buf u;
        buf_init(&u);
        buf_printf(&u, "http://%s", v);
        url = sh_quote(u.data);
        buf_free(&u);
      }
      continue;
    }
    bool is_long = v[1] == '-';
    for (size_t k = is_long ? 2 : 1; v[k]; k++) {
      const char *name = is_long ? v + 2 : curl_short_name(v[k]);
      if (!name) goto done;
      bool takes_value = str_in(name, valued) || str_in(name, dropped_with_value);
      if (!takes_value) {
        if (strcmp(name, "fail") == 0) strlist_push(&flags, xstrdup("-f"));
        else if (strcmp(name, "insecure") == 0) strlist_push(&flags, xstrdup("-k"));
        else if (str_in(name, report)) {
          body = false;
          if (strcmp(name, "head") == 0) strlist_push(&flags, xstrdup("-I"));
        } else if (!str_in(name, dropped)) goto done;
        if (is_long) break;
        continue;
      }
      const char *val;
      char *arg;
      if (!is_long && v[k + 1]) {
        if (strchr(raw, '$')) goto done;
        val = v + k + 1;
        arg = sh_quote(val);
      } else {
        if (++i >= n) goto done;
        val = vals.items[i];
        arg = xstrdup(raws.items[i]);
      }
      if (str_in(name, dropped_with_value)) {
        free(arg);
        break;
      }
      const char *flag = NULL;
      bool usable = true;
      if (strcmp(name, "request") == 0) flag = "-X";
      else if (strcmp(name, "header") == 0) {
        flag = "-H";
        usable = val[0] != '@';
      } else if (strcmp(name, "user") == 0) flag = "-u";
      else if (strcmp(name, "max-time") == 0) {
        flag = "-m";
        timed = true;
      } else if (strcmp(name, "output") == 0) {
        if (strcmp(val, "-") == 0) {
          free(arg);
          break;
        }
        flag = "-o";
        saved = true;
      } else if (strcmp(name, "user-agent") == 0) {
        usable = strchr(val, '$') == NULL;
        Buf h;
        buf_init(&h);
        buf_printf(&h, "user-agent: %s", val);
        free(arg);
        arg = sh_quote(h.data);
        buf_free(&h);
        flag = "-H";
      } else {
        usable = !has_data;
        has_data = true;
        flag = strcmp(name, "data") == 0 ? "-d" : strcmp(name, "data-raw") == 0 ? "--data-raw" : "--data-binary";
      }
      if (!usable) {
        free(arg);
        goto done;
      }
      strlist_push(&flags, xstrdup(flag));
      strlist_push(&flags, arg);
      break;
    }
  }
  if (!url) goto done;

  Buf o;
  buf_init(&o);
  for (size_t k = 0; k < prog; k++) buf_printf(&o, "%s ", raws.items[k]);
  buf_put(&o, "ax");
  if (body && !saved) buf_put(&o, " --body");
  if (saved) buf_put(&o, timed ? " --max-bytes 1000000000" : " --max-bytes 1000000000 -m 600");
  for (size_t k = 0; k < flags.len; k++) buf_printf(&o, " %s", flags.items[k]);
  buf_printf(&o, " %s", url);
  for (size_t k = 0; k < tail.len; k++) buf_printf(&o, " %s", tail.items[k]);
  out = buf_take(&o);

done:
  free(url);
  strlist_free(&raws);
  strlist_free(&vals);
  strlist_free(&flags);
  strlist_free(&tail);
  return out;
}

static char *shell_seg_to_bashka(const char *seg, size_t len) {
  static const char *const shells[] = { "sh", "bash", "zsh", "dash", NULL };
  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  char *out = NULL;
  if (has_substitution(seg, len) || !split_tokens_q(seg, len, &raws, &vals)) goto done;
  size_t n = raws.len;
  size_t i = 0;
  while (i < n && is_assignment(vals.items[i])) i++;
  size_t prog = i;
  if (i >= n || !str_in(base_name(vals.items[i++]), shells)) goto done;
  if (i < n && strcmp(vals.items[i], "-") == 0 && i + 1 == n) {
    i++;
  } else if (i < n) {
    if (strcmp(vals.items[i++], "-s") != 0) goto done;
    if (i < n && strcmp(vals.items[i], "--") == 0) i++;
  }
  for (size_t k = i; k < n; k++) {
    if (tok_is_redirect(raws.items[k])) goto done;
  }
  Buf o;
  buf_init(&o);
  for (size_t k = 0; k < prog; k++) buf_printf(&o, "%s ", raws.items[k]);
  buf_put(&o, "bashka --non-interactive");
  if (i < n) buf_put(&o, " --");
  for (; i < n; i++) buf_printf(&o, " %s", raws.items[i]);
  out = buf_take(&o);

done:
  strlist_free(&raws);
  strlist_free(&vals);
  return out;
}

static char *rewrite_fetch_at(const char *cmd, size_t start, size_t *end) {
  char *fetch = curl_seg_to_ax(cmd + start, *end - start);
  bool was_curl = fetch != NULL;
  if (!fetch) {
    fetch = xstrdup_n(cmd + start, *end - start);
    if (!strstr(fetch, "--body") || !re_match_line(fetch, "^ax[[:space:]](.*[[:space:]])?--body([[:space:]]|$)", 0)) {
      free(fetch);
      return NULL;
    }
  }
  size_t p = *end;
  while (cmd[p] == ' ' || cmd[p] == '\t') p++;
  if (cmd[p] == '|' && cmd[p + 1] != '|' && cmd[p + 1] != '&') {
    p++;
    while (isspace((unsigned char)cmd[p])) p++;
    size_t shell_end = segment_end(cmd, p);
    char *runner = shell_seg_to_bashka(cmd + p, shell_end - p);
    if (runner) {
      Buf o;
      buf_init(&o);
      buf_printf(&o, "%s | %s", fetch, runner);
      free(runner);
      free(fetch);
      *end = shell_end;
      return buf_take(&o);
    }
  }
  if (was_curl) return fetch;
  free(fetch);
  return NULL;
}

static bool invokes_curl(const char *seg) {
  return has_word(seg, "curl", "/") &&
         re_match_line(seg,
                       "^((sudo|nohup|time|env|xargs|exec)([[:space:]]+(-[^[:space:]]*|[A-Za-z_][A-Za-z0-9_]*=[^[:space:]]*))*[[:space:]]+"
                       "|command[[:space:]]+|timeout[[:space:]]+[0-9.]+[smh]?[[:space:]]+)?([^[:space:]]*/)?curl([[:space:]]|$)",
                       0);
}

static bool invokes_wrangler(const char *seg) {
  return strstr(seg, "wrangler") != NULL &&
         re_match_line(seg,
                       "^((sudo|nohup|time|env|xargs|exec)([[:space:]]+(-C[[:space:]]+[^[:space:]]+|-[^[:space:]]*|[A-Za-z_][A-Za-z0-9_]*=[^[:space:]]*))*[[:space:]]+"
                       "|-C[[:space:]]+[^[:space:]]+[[:space:]]+|command[[:space:]]+|timeout[[:space:]]+[0-9.]+[smh]?[[:space:]]+)?"
                       "((bunx|npx|pnpx|bun[[:space:]]+(x|run)|(pnpm|yarn)([[:space:]]+(exec|dlx|run))?|npm[[:space:]]+exec)([[:space:]]+-[^[:space:]]*)*[[:space:]]+)?"
                       "([^[:space:]]*/)?wrangler(@[^[:space:]]+)?([[:space:]]|$)",
                       0);
}

static bool runs_node_script(const char *seg) {
  regmatch_t m[1];
  return has_word(seg, "node", "/") &&
         re_match_whole(seg,
                        "^((do|then|else|if|elif|while|until|!|-C[[:space:]]+[^[:space:]]+|-[^CvV[:space:]][^[:space:]]*|[A-Za-z_][A-Za-z0-9_]*=[^[:space:]]*|timeout[[:space:]]+[0-9.]+[smh]?)[[:space:]]+)*"
                        "([^[:space:]]*/)?node([[:space:]]+|$)",
                        0, m, 1) &&
         !match_exact_re(seg + m[0].rm_eo, "^(-v|--version|-h|--help|-c|--check)([[:space:]]|$)");
}

#define BURNER_LEAD \
  "^([^&]*&[[:space:]]*)?" \
  "((do|then|else|nice|sudo|nohup|time|env|exec|command|caffeinate|g?timeout|-[^[:space:]]*|[0-9.]+[smhd]?|[A-Za-z_][A-Za-z0-9_]*=[^[:space:]]*)[[:space:]]+)*"

static bool burns_cpu(const char *seg) {
  return (has_word(seg, "yes", "/") &&
          re_match_line(seg,
                        BURNER_LEAD "(/[^[:space:]]*/)?yes(&|([[:space:]]+[^[:space:]<>&]+)*[[:space:]]+[1&]?)?>>?[[:space:]]*/dev/null([[:space:];&]|$)",
                        0)) ||
         (strstr(seg, "stress") != NULL &&
          re_match_line(seg, BURNER_LEAD "(nix[[:space:]]+run[[:space:]]+[^[:space:]]*#|/[^[:space:]]*/bin/)?stress(-ng)?([[:space:]]|$)", 0));
}

static bool has_empty_loop(const StrList *segs) {
  bool in_loop = false;
  for (size_t i = 0; i < segs->len; i++) {
    const char *seg = segs->items[i];
    if (re_match_line(seg, "^(.*[[:space:]])?(while[[:space:]]+(:|true)|until[[:space:]]+false)[[:space:]]*$", 0)) {
      in_loop = true;
    } else if (in_loop && re_match_line(seg, "^done([[:space:]]|$)", 0)) {
      return true;
    } else if (!re_match_line(seg, "^(do([[:space:]]+(:|true))?|:|true)?[[:space:]]*$", 0)) {
      in_loop = false;
    }
  }
  return false;
}

static bool runs_remote_script(const char *cmd) {
  static const char *const patterns[] = {
    "(^|[;&|([:space:]])(curl|ax)[[:space:]][^|;]*[|][[:space:]]*((sudo|env)[[:space:]]+)?"
    "([A-Za-z_][A-Za-z0-9_]*=[^[:space:]]*[[:space:]]+)*([^[:space:]|;&]*/)?(ba|z|da)?sh([[:space:];&|)]|$)",
    "(^|[;&|([:space:]/])((ba|z|da)?sh|eval|source|[.])[[:space:]]+(-[a-z]+[[:space:]]+)?\"?[$<][(][[:space:]]*(curl|ax)[[:space:]]",
  };
  if (!has_word(cmd, "curl", ";&|(") && !has_word(cmd, "ax", ";&|(")) return false;
  for (size_t i = 0; i < sizeof patterns / sizeof patterns[0]; i++) {
    regex_t re;
    regmatch_t m[3];
    regcomp(&re, patterns[i], REG_EXTENDED);
    size_t off = 0;
    bool hit = false;
    while (!hit && cmd[off] && regexec(&re, cmd + off, 3, m, off ? REG_NOTBOL : 0) == 0) {
      size_t at = off + (size_t)m[2].rm_so;
      hit = !offset_in_quotes(cmd, at);
      off = at + 1;
    }
    regfree(&re);
    if (hit) return true;
  }
  return false;
}

static bool bfd_takes(const char *cmd, size_t start) {
  char *seg = xstrdup_n(cmd + start, segment_end(cmd, start) - start);
  bool unsupported = re_match_line(
      seg,
      "[[:space:]](-o|--(no-require-git|no-ignore-parent|no-global-ignore-file|exact|regex|format|owner|"
      "ignore-file|ignore-vcs|ignore|path-separator|relative-path|hyperlink|no-hidden|changed-after|newer|"
      "maxdepth))([=[:space:]]|$)",
      0);
  free(seg);
  return !unsupported;
}

static bool in_command_subst(const char *cmd, size_t at) {
  bool in_sq = false;
  bool in_dq = false;
  bool in_bt = false;
  char kinds[64];
  size_t depth = 0;
  for (size_t i = 0; i < at; i++) {
    char c = cmd[i];
    if (in_sq) {
      if (c == '\'') in_sq = false;
      continue;
    }
    if (c == '\\') {
      i++;
      continue;
    }
    if (c == '`') in_bt = !in_bt;
    else if (c == '"') in_dq = !in_dq;
    else if (c == '\'' && !in_dq) in_sq = true;
    else if (c == '(' && depth < sizeof kinds) kinds[depth++] = i > 0 && strchr("$<>", cmd[i - 1]) ? 'S' : 'P';
    else if (c == ')' && depth > 0) depth--;
  }
  for (size_t k = 0; k < depth; k++) {
    if (kinds[k] == 'S') return true;
  }
  return in_bt;
}

static bool output_is_read_whole(const char *cmd, size_t start, size_t end) {
  if (in_command_subst(cmd, start)) return false;
  size_t k = end + strspn(cmd + end, " \t");
  if (cmd[k] != '|' || cmd[k + 1] == '|') return true;
  k++;
  k += strspn(cmd + k, " \t");
  size_t stop = segment_end(cmd, k);
  char *next = xstrdup_n(cmd + k, stop - k);
  bool trims = match_exact_re(next, "^(head|tail)([[:space:]]+-[^[:space:]]+|[[:space:]]+[0-9]+)*$");
  free(next);
  stop += strspn(cmd + stop, " \t");
  return trims && (cmd[stop] != '|' || cmd[stop + 1] == '|');
}

static bool redirects_stderr_only(const char *raw) {
  return strncmp(raw, "2>", 2) == 0;
}

static bool blsd_takes_lsd(const char *cmd, size_t start) {
  char *seg = xstrdup_n(cmd + start, segment_end(cmd, start) - start);
  bool unsupported = re_match_line(seg, "[[:space:]](-[A-Za-z0-9]*Z|--context|--date(=|[[:space:]]+)locale)([=[:space:]]|$)", 0);
  free(seg);
  return !unsupported;
}

static bool is_digits_str(const char *s) {
  if (!s || !s[0]) return false;
  for (size_t i = 0; s[i]; i++) {
    if (!isdigit((unsigned char)s[i])) return false;
  }
  return true;
}

static bool is_when_val(const char *s) {
  return s && (strcmp(s, "always") == 0 || strcmp(s, "auto") == 0 || strcmp(s, "never") == 0);
}

static bool push_pipe_globs(StrList *out, const char *val) {
  if (!val || !val[0]) return false;
  const char *p = val;
  for (;;) {
    const char *bar = strchr(p, '|');
    size_t len = bar ? (size_t)(bar - p) : strlen(p);
    if (len == 0) return false;
    char *part = xstrdup_n(p, len);
    strlist_push(out, sh_quote(part));
    free(part);
    if (!bar) break;
    p = bar + 1;
  }
  return true;
}

static void append_blsd_long_flags(Buf *o, bool bytes_size, bool iso_date, bool on_i, bool on_n, bool on_git) {
  buf_put(o, " --permission octal");
  buf_put(o, bytes_size ? " --size bytes" : " --size short");
  if (iso_date) buf_put(o, " --date iso");
  buf_put(o, " --blocks ");
  if (on_i) buf_put(o, "inode,");
  buf_put(o, "permission,");
  if (on_n) buf_put(o, "user,group,");
  buf_put(o, "size,date,");
  if (on_git) buf_put(o, "git,");
  buf_put(o, "name");
}

static bool is_eza_only_seg(const char *seg) {
  static const char *const eza_long[] = {
    "only-dirs", "only-files", "show-symlinks", "follow-symlinks", "extended", "flags", "mounts", "context",
    "git-repos", "git-repos-no-status", "short-nix", "loc", "code", "color-scale", "color-scale-mode",
    "smart-group", "across", "modified", "accessed", "changed", "created", "absolute", "stdin",
    "octal-permissions", "links", "binary", "blocksize", "group", "version", "help", NULL
  };
  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  bool hit = false;
  if (!split_tokens_q(seg, strlen(seg), &raws, &vals)) goto done;
  for (size_t i = 1; i < vals.len && !hit; i++) {
    const char *v = vals.items[i];
    if (strcmp(v, "--") == 0) break;
    if (v[0] != '-' || !v[1]) continue;
    if (v[1] == '-') {
      const char *eq = strchr(v + 2, '=');
      char *key = eq ? xstrdup_n(v + 2, (size_t)(eq - (v + 2))) : xstrdup(v + 2);
      hit = str_in(key, eza_long);
      free(key);
    } else {
      for (size_t k = 1; v[k]; k++) {
        if (strchr("LIwst", v[k]) != NULL) break;
        if (strchr("Df@OMZxmuUHSgobv?", v[k]) != NULL) {
          hit = true;
          break;
        }
      }
    }
  }
done:
  strlist_free(&raws);
  strlist_free(&vals);
  return hit;
}

static char *rewrite_ls_at(const char *cmd, size_t start, size_t *end) {
  size_t len = *end - start;
  if (strncmp(cmd + start, "ls", 2) != 0 || (len > 2 && !isspace((unsigned char)cmd[start + 2]))) return NULL;
  if (has_substitution(cmd + start, len) || !output_is_read_whole(cmd, start, *end)) return NULL;
  StrList raws, vals, rest;
  strlist_init(&raws);
  strlist_init(&vals);
  strlist_init(&rest);
  char *out = NULL;
  bool on[128] = { false };
  bool end_opts = false;
  bool operand = false;
  if (!split_tokens_q(cmd + start, len, &raws, &vals)) goto done;
  for (size_t i = 1; i < raws.len; i++) {
    const char *raw = raws.items[i];
    const char *v = vals.items[i];
    if (tok_is_redirect(raw)) {
      if (!redirects_stderr_only(raw)) goto done;
      strlist_push(&rest, xstrdup(raw));
      if (tok_is_bare_redirect(raw) && i + 1 < raws.len) strlist_push(&rest, xstrdup(raws.items[++i]));
      continue;
    }
    if (end_opts || v[0] != '-' || !v[1]) {
      operand = true;
      strlist_push(&rest, xstrdup(raw));
      continue;
    }
    if (operand) goto done;
    if (strcmp(v, "--") == 0) {
      end_opts = true;
      strlist_push(&rest, xstrdup(raw));
      continue;
    }
    for (size_t k = 1; v[k]; k++) {
      if (strchr("laA1dRFtSrhTGL", v[k]) == NULL) goto done;
      on[(unsigned char)v[k]] = true;
    }
  }
  if ((on['t'] && on['S']) || (on['d'] && on['R'])) goto done;

  bool has_all = on['a'] || on['A'];
  Buf shorts, o;
  buf_init(&shorts);
  if (on['l']) buf_putc(&shorts, 'l');
  if (has_all) buf_putc(&shorts, 'A');
  if (on['d']) buf_putc(&shorts, 'd');
  if (on['R']) buf_putc(&shorts, 'R');
  if (on['1'] && !on['l']) buf_putc(&shorts, '1');
  if (on['F']) buf_putc(&shorts, 'F');
  else if (on['l']) buf_putc(&shorts, 'p');
  if (on['L']) buf_putc(&shorts, 'L');
  if (on['t']) buf_putc(&shorts, 't');
  if (on['S']) buf_putc(&shorts, 'S');
  if (on['r']) buf_putc(&shorts, 'r');
  buf_init(&o);
  buf_put(&o, "blsd");
  if (shorts.len) buf_printf(&o, " -%s", shorts.data);
  if (on['l']) append_blsd_long_flags(&o, !on['h'], !on['T'], false, false, false);
  if (on['l'] && !on['t'] && !on['S'] && !on['d']) buf_put(&o, " --group-directories-first");
  if (on['R'] && !has_all) buf_put(&o, " --gitignore");
  else if (on['R'] && has_all) buf_put(&o, " -I .git -I .jj");
  for (size_t i = 0; i < rest.len; i++) buf_printf(&o, " %s", rest.items[i]);
  buf_free(&shorts);
  out = buf_take(&o);

done:
  strlist_free(&raws);
  strlist_free(&vals);
  strlist_free(&rest);
  return out;
}

static char *rewrite_eza_at(const char *cmd, size_t start, size_t *end) {
  size_t len = *end - start;
  if (strncmp(cmd + start, "eza", 3) != 0 || (len > 3 && !isspace((unsigned char)cmd[start + 3]))) return NULL;
  if (has_substitution(cmd + start, len) || !output_is_read_whole(cmd, start, *end)) return NULL;
  StrList raws, vals, ignores, rest;
  strlist_init(&raws);
  strlist_init(&vals);
  strlist_init(&ignores);
  strlist_init(&rest);
  char *out = NULL;
  char *depth_arg = NULL;
  char *width_arg = NULL;
  bool on_l = false, on_A = false, on_1 = false, on_d = false, on_R = false, on_T = false;
  bool on_r = false, on_i = false, on_n = false, on_F = false, on_L = false, on_N = false;
  bool on_bytes = false, on_grid = false, on_total = false, on_git = false, on_gitignore = false;
  bool on_nosym = false, on_header = false, end_opts = false;
  int a_count = 0;
  const char *group_dirs = NULL, *color_when = NULL, *icon_when = NULL, *link_when = NULL, *ind_style = NULL;
  if (!split_tokens_q(cmd + start, len, &raws, &vals)) goto done;
  for (size_t i = 1; i < raws.len; i++) {
    const char *raw = raws.items[i];
    const char *v = vals.items[i];
    if (tok_is_redirect(raw)) {
      if (!redirects_stderr_only(raw)) goto done;
      strlist_push(&rest, xstrdup(raw));
      if (tok_is_bare_redirect(raw) && i + 1 < raws.len) strlist_push(&rest, xstrdup(raws.items[++i]));
      continue;
    }
    if (end_opts || v[0] != '-' || !v[1]) {
      strlist_push(&rest, xstrdup(raw));
      continue;
    }
    if (strcmp(v, "--") == 0) {
      end_opts = true;
      strlist_push(&rest, xstrdup(raw));
      continue;
    }
    if (v[1] == '-') {
      const char *eq = strchr(v + 2, '=');
      size_t klen = eq ? (size_t)(eq - (v + 2)) : strlen(v + 2);
      const char *ev = eq ? eq + 1 : NULL;
      if (klen == 0) goto done;
      char *key = xstrdup_n(v + 2, klen);
      bool ok = true;
      if (!ev && strcmp(key, "long") == 0) on_l = true;
      else if (!ev && strcmp(key, "all") == 0) a_count++;
      else if (!ev && strcmp(key, "almost-all") == 0) on_A = true;
      else if (!ev && strcmp(key, "oneline") == 0) on_1 = true;
      else if (!ev && strcmp(key, "grid") == 0) on_grid = true;
      else if (!ev && strcmp(key, "recurse") == 0) on_R = true;
      else if (!ev && strcmp(key, "tree") == 0) on_T = true;
      else if (!ev && strcmp(key, "treat-dirs-as-files") == 0) on_d = true;
      else if (!ev && strcmp(key, "dereference") == 0) on_L = true;
      else if (!ev && strcmp(key, "reverse") == 0) on_r = true;
      else if (!ev && strcmp(key, "inode") == 0) on_i = true;
      else if (!ev && strcmp(key, "numeric") == 0) on_n = true;
      else if (!ev && strcmp(key, "bytes") == 0) on_bytes = true;
      else if (!ev && strcmp(key, "total-size") == 0) on_total = true;
      else if (!ev && strcmp(key, "group-directories-first") == 0) group_dirs = "first";
      else if (!ev && strcmp(key, "group-directories-last") == 0) group_dirs = "last";
      else if (!ev && strcmp(key, "git-ignore") == 0) on_gitignore = true;
      else if (!ev && strcmp(key, "git") == 0) on_git = true;
      else if (!ev && strcmp(key, "no-quotes") == 0) on_N = true;
      else if (!ev && strcmp(key, "no-symlinks") == 0) on_nosym = true;
      else if (!ev && strcmp(key, "header") == 0) on_header = true;
      else if (strcmp(key, "color") == 0 || strcmp(key, "icons") == 0 || strcmp(key, "hyperlink") == 0 ||
               strcmp(key, "classify") == 0) {
        const char *w = ev;
        if (!w) {
          if (i + 1 < raws.len && is_when_val(vals.items[i + 1])) w = vals.items[++i];
          else if (i + 1 == raws.len || vals.items[i + 1][0] == '-') w = "always";
          else ok = false;
        } else if (!is_when_val(w)) {
          ok = false;
        }
        if (ok) {
          if (strcmp(key, "color") == 0) color_when = w;
          else if (strcmp(key, "icons") == 0) icon_when = w;
          else if (strcmp(key, "hyperlink") == 0) link_when = w;
          else if (strcmp(w, "always") == 0) on_F = true;
          else if (strcmp(w, "never") == 0) ind_style = "none";
          else ok = false;
        }
      } else if (strcmp(key, "level") == 0 || strcmp(key, "width") == 0 || strcmp(key, "ignore-glob") == 0) {
        const char *val = ev;
        const char *vraw = raw;
        if (!val) {
          if (i + 1 >= raws.len) ok = false;
          else {
            vraw = raws.items[++i];
            val = vals.items[i];
          }
        }
        if (ok && strchr(vraw, '$') != NULL) ok = false;
        if (ok && strcmp(key, "level") == 0) {
          if (!is_digits_str(val)) ok = false;
          else {
            free(depth_arg);
            depth_arg = xstrdup(val);
          }
        } else if (ok && strcmp(key, "width") == 0) {
          if (!is_digits_str(val)) ok = false;
          else {
            free(width_arg);
            width_arg = xstrdup(val);
          }
        } else if (ok) {
          ok = push_pipe_globs(&ignores, val);
        }
      } else {
        ok = false;
      }
      free(key);
      if (!ok) goto done;
      continue;
    }
    for (size_t k = 1; v[k]; k++) {
      char c = v[k];
      if (c == 'l') on_l = true;
      else if (c == 'a') a_count++;
      else if (c == 'A') on_A = true;
      else if (c == '1') on_1 = true;
      else if (c == 'd') on_d = true;
      else if (c == 'R') on_R = true;
      else if (c == 'T') on_T = true;
      else if (c == 'r') on_r = true;
      else if (c == 'i') on_i = true;
      else if (c == 'n') on_n = true;
      else if (c == 'F') {
        if (!v[k + 1] && i + 1 < raws.len && is_when_val(vals.items[i + 1])) {
          const char *w = vals.items[++i];
          if (strcmp(w, "always") == 0) on_F = true;
          else if (strcmp(w, "never") == 0) ind_style = "none";
          else goto done;
        } else {
          on_F = true;
        }
      } else if (c == 'X') on_L = true;
      else if (c == 'B') on_bytes = true;
      else if (c == 'G') on_grid = true;
      else if (c == 'h') on_header = true;
      else if (c == 'L' || c == 'w' || c == 'I') {
        const char *val = v[k + 1] ? v + k + 1 : NULL;
        const char *vraw = raw;
        if (!val) {
          if (i + 1 >= raws.len) goto done;
          vraw = raws.items[++i];
          val = vals.items[i];
        }
        if (strchr(vraw, '$') != NULL) goto done;
        if (c == 'L') {
          if (!is_digits_str(val)) goto done;
          free(depth_arg);
          depth_arg = xstrdup(val);
        } else if (c == 'w') {
          if (!is_digits_str(val)) goto done;
          free(width_arg);
          width_arg = xstrdup(val);
        } else if (!push_pipe_globs(&ignores, val)) {
          goto done;
        }
        break;
      } else {
        goto done;
      }
    }
  }
  if ((on_R && (on_d || on_T)) || (on_git && !on_l) || (depth_arg && !on_T && !on_R)) goto done;
  if (on_n) on_l = true;

  bool has_all = a_count > 0 || on_A;
  bool use_gitignore = on_gitignore || ((on_T || on_R) && !has_all);
  bool filter_vcs_dirs = (on_T || on_R) && has_all && a_count < 2;
  const char *eff_group = group_dirs ? group_dirs : ((on_T || (on_l && !on_d)) ? "first" : NULL);

  Buf shorts, o;
  buf_init(&shorts);
  if (on_l) buf_putc(&shorts, 'l');
  if (a_count >= 2) buf_putc(&shorts, 'a');
  else if (has_all) buf_putc(&shorts, 'A');
  if (on_d) buf_putc(&shorts, 'd');
  if (on_R) buf_putc(&shorts, 'R');
  if (on_1 && !on_l && !on_grid && !on_T) buf_putc(&shorts, '1');
  if (on_r) buf_putc(&shorts, 'r');
  if (on_i && !on_l) buf_putc(&shorts, 'i');
  if (on_n) buf_putc(&shorts, 'n');
  if (on_F) buf_putc(&shorts, 'F');
  else if (on_l && !ind_style) buf_putc(&shorts, 'p');
  if (on_L) buf_putc(&shorts, 'L');
  if (on_N) buf_putc(&shorts, 'N');
  buf_init(&o);
  buf_put(&o, "blsd");
  if (shorts.len) buf_printf(&o, " -%s", shorts.data);
  if (on_T) buf_put(&o, " --tree");
  else if (on_grid) buf_put(&o, " --grid");
  if (on_l) append_blsd_long_flags(&o, on_bytes, true, on_i, on_n, on_git);
  if (on_total) buf_put(&o, " --total-size");
  if (use_gitignore) buf_put(&o, " --gitignore");
  if (on_nosym) buf_put(&o, " --no-symlink");
  if (on_header) buf_put(&o, " --header");
  if (eff_group) buf_put(&o, strcmp(eff_group, "first") == 0 ? " --group-directories-first" : " --group-dirs last");
  if (ind_style) buf_printf(&o, " --indicator-style %s", ind_style);
  if (color_when) buf_printf(&o, " --color %s", color_when);
  if (icon_when) buf_printf(&o, " --icon %s", icon_when);
  if (link_when) buf_printf(&o, " --hyperlink %s", link_when);
  if (depth_arg) buf_printf(&o, " --depth %s", depth_arg);
  if (width_arg) buf_printf(&o, " -w %s", width_arg);
  if (filter_vcs_dirs) buf_put(&o, " -I .git -I .jj");
  for (size_t i = 0; i < ignores.len; i++) buf_printf(&o, " -I %s", ignores.items[i]);
  for (size_t i = 0; i < rest.len; i++) buf_printf(&o, " %s", rest.items[i]);
  buf_free(&shorts);
  out = buf_take(&o);

done:
  free(depth_arg);
  free(width_arg);
  strlist_free(&raws);
  strlist_free(&vals);
  strlist_free(&ignores);
  strlist_free(&rest);
  return out;
}

static char *find_skip_dir(const char *pattern, bool root_is_dot) {
  size_t len = strlen(pattern);
  if (len < 5 || strcmp(pattern + len - 2, "/*") != 0) return NULL;
  bool anchored = strncmp(pattern, "./", 2) == 0;
  if (!anchored && strncmp(pattern, "*/", 2) != 0) return NULL;
  if (anchored && !root_is_dot) return NULL;
  char *name = xstrdup_n(pattern + 2, len - 4);
  char *out = NULL;
  if (match_exact_re(name, "^[A-Za-z0-9_.@-]+$")) {
    Buf g;
    buf_init(&g);
    buf_printf(&g, "%s%s/", anchored ? "/" : "", name);
    out = sh_quote(g.data);
    buf_free(&g);
  }
  free(name);
  return out;
}

static char *rewrite_find_at(const char *cmd, size_t start, size_t *end) {
  size_t len = *end - start;
  if (strncmp(cmd + start, "find", 4) != 0 || len < 5 || !isspace((unsigned char)cmd[start + 4])) return NULL;
  if (has_substitution(cmd + start, len)) return NULL;
  StrList raws, vals, roots, skips, tail;
  strlist_init(&raws);
  strlist_init(&vals);
  strlist_init(&roots);
  strlist_init(&skips);
  strlist_init(&tail);
  char *out = NULL;
  const char *name = NULL;
  const char *type = NULL;
  const char *max_depth = NULL;
  const char *min_depth = NULL;
  bool ignore_case = false;
  bool print0 = false;
  bool root_is_dot = true;
  if (!split_tokens_q(cmd + start, len, &raws, &vals)) goto done;
  size_t i = 1;
  for (; i < raws.len && vals.items[i][0] != '-' && !tok_is_redirect(raws.items[i]); i++) {
    if (strchr("!(\\#", raws.items[i][0]) != NULL) break;
    if (strcmp(vals.items[i], ".") != 0) root_is_dot = false;
    strlist_push(&roots, xstrdup(raws.items[i]));
  }
  for (; i < raws.len; i++) {
    const char *raw = raws.items[i];
    const char *v = vals.items[i];
    if (tok_is_redirect(raw)) {
      strlist_push(&tail, xstrdup(raw));
      if (tok_is_bare_redirect(raw) && i + 1 < raws.len) strlist_push(&tail, xstrdup(raws.items[++i]));
      continue;
    }
    if (strcmp(v, "-print") == 0) continue;
    if (strcmp(v, "-print0") == 0) {
      print0 = true;
      continue;
    }
    if (print0 || i + 1 >= raws.len) goto done;
    const char *arg = vals.items[++i];
    if ((strcmp(v, "-name") == 0 || strcmp(v, "-iname") == 0) && !name) {
      name = raws.items[i];
      ignore_case = v[1] == 'i';
    } else if (strcmp(v, "-type") == 0 && !type && match_exact_re(arg, "^[fdl]$")) {
      type = arg;
    } else if (strcmp(v, "-maxdepth") == 0 && match_exact_re(arg, "^[1-9][0-9]*$")) {
      max_depth = arg;
    } else if (strcmp(v, "-mindepth") == 0 && match_exact_re(arg, "^[1-9][0-9]*$")) {
      min_depth = arg;
    } else if ((strcmp(v, "-not") == 0 || strcmp(v, "!") == 0) && strcmp(arg, "-path") == 0 && i + 1 < raws.len) {
      char *skip = find_skip_dir(vals.items[++i], root_is_dot);
      if (!skip) goto done;
      strlist_push(&skips, xstrdup("-E"));
      strlist_push(&skips, skip);
    } else {
      goto done;
    }
  }
  bool files_only = type && type[0] == 'f';
  if (skips.len && !files_only) goto done;
  bool lists_root = !name && !min_depth && (!type || type[0] == 'd');
  if (lists_root && (print0 || tail.len || !output_is_read_whole(cmd, start, *end))) goto done;

  Buf o;
  buf_init(&o);
  buf_put(&o, "bfd -H -I");
  if (type) buf_printf(&o, " -t %s", type);
  if (max_depth) buf_printf(&o, " -d %s", max_depth);
  if (min_depth) buf_printf(&o, " --min-depth %s", min_depth);
  for (size_t k = 0; k < skips.len; k++) buf_printf(&o, " %s", skips.items[k]);
  if (print0) buf_put(&o, " -0");
  if (name) buf_put(&o, ignore_case ? " -i" : " -s");
  buf_printf(&o, " -g %s", name ? name : "'*'");
  if (!roots.len) buf_put(&o, " .");
  for (size_t k = 0; k < roots.len; k++) buf_printf(&o, " %s", roots.items[k]);
  for (size_t k = 0; k < tail.len; k++) buf_printf(&o, " %s", tail.items[k]);
  out = buf_take(&o);

done:
  strlist_free(&raws);
  strlist_free(&vals);
  strlist_free(&roots);
  strlist_free(&skips);
  strlist_free(&tail);
  return out;
}

static bool is_du_summary(const char *s) {
  if (strncmp(s, "du", 2) != 0 || !is_blank_char(s[2])) return false;
  s += 2;
  while (is_blank_char(*s)) s++;
  if (*s++ != '-') return false;
  int units = 0;
  bool summary = false;
  for (; *s && strchr("csxhkm", *s); s++) {
    if (strchr("hkm", *s)) units++;
    if (*s == 's') summary = true;
  }
  if (units != 1 || !summary) return false;
  while (*s && *s != '\n') {
    if (!is_blank_char(*s)) return false;
    while (is_blank_char(*s)) s++;
    if (!*s || *s == '\n' || *s == '-') return false;
    s += strcspn(s, SPACES);
  }
  return true;
}

static char *rewrite_du_at(const char *cmd, size_t start, size_t *end) {
  char *seg = xstrdup_n(cmd + start, *end - start);
  char *repl = NULL;
  if (is_du_summary(seg)) {
    Buf out;
    buf_init(&out);
    buf_printf(&out, "b%s", seg);
    repl = buf_take(&out);
  }
  free(seg);
  return repl;
}

static const char *cat_rewrite_dir = NULL;

static char *dir_at_offset(const char *cmd, size_t target_off, const char *initial_cwd) {
  const char *home = getenv("HOME");
  char *cur_dir = xstrdup((initial_cwd && initial_cwd[0]) ? initial_cwd : ".");
  char *dir_stack[32];
  size_t dir_depth = 0;
  char paren_kind[64];
  size_t pdepth = 0;
  bool at_start = true;
  bool in_sq = false;
  bool in_dq = false;

  for (size_t i = 0; cmd[i] && i < target_off;) {
    char c = cmd[i];
    if (in_sq) {
      if (c == '\'') in_sq = false;
      i++;
      continue;
    }
    if (in_dq) {
      if (c == '\\' && cmd[i + 1]) i++;
      else if (c == '"') in_dq = false;
      i++;
      continue;
    }
    if (c == '\\' && cmd[i + 1]) {
      i += 2;
      at_start = false;
      continue;
    }
    if (c == '\'' || c == '"') {
      if (c == '\'') in_sq = true;
      else in_dq = true;
      at_start = false;
      i++;
      continue;
    }
    if (c == '(') {
      bool is_subst = (i > 0 && (cmd[i - 1] == '$' || cmd[i - 1] == '<' || cmd[i - 1] == '>'));
      if (pdepth < sizeof(paren_kind)) paren_kind[pdepth++] = is_subst ? 'S' : 'P';
      if (!is_subst && dir_depth < 32) dir_stack[dir_depth++] = xstrdup(cur_dir);
      at_start = true;
      i++;
      continue;
    }
    if (c == ')') {
      char pk = (pdepth > 0) ? paren_kind[--pdepth] : 'P';
      if (pk == 'P') {
        if (dir_depth > 0) {
          free(cur_dir);
          cur_dir = dir_stack[--dir_depth];
        }
        at_start = true;
      }
      i++;
      continue;
    }
    if (strchr(";|&\n", c) != NULL ||
        (c == '{' && at_start && isspace((unsigned char)cmd[i + 1])) ||
        (c == '}' && at_start)) {
      at_start = true;
      i++;
      continue;
    }
    if (isspace((unsigned char)c)) {
      i++;
      continue;
    }
    if (!at_start) {
      i++;
      continue;
    }
    size_t seg_end = segment_end(cmd, i);
    bool is_pipe = false;
    (void)seg_pipes_to_filter(cmd, seg_end, &is_pipe);
    StrList raws, vals;
    strlist_init(&raws);
    strlist_init(&vals);
    if (split_tokens_q(cmd + i, seg_end - i, &raws, &vals)) {
      size_t idx = skip_cmd_wrappers(&vals);
      step_cd_dir(&vals, idx, is_pipe, home, &cur_dir);
    }
    strlist_free(&raws);
    strlist_free(&vals);
    at_start = false;
    i++;
  }
  free_dir_stack(dir_stack, dir_depth);
  return cur_dir;
}

static bool cat_rewrite_long = false;

static char *rewrite_cat_at(const char *cmd, size_t start, size_t *end) {
  char *seg = xstrdup_n(cmd + start, *end - start);
  char *repl = NULL;
  if (strncmp(seg, "cat", 3) == 0 && isspace((unsigned char)seg[3])) {
    StrList raws, vals;
    strlist_init(&raws);
    strlist_init(&vals);
    bool plain = split_tokens_q(seg, strlen(seg), &raws, &vals);
    for (size_t i = 1; plain && i < vals.len; i++) {
      if (vals.items[i][0] == '-' && strcmp(vals.items[i], "-n") != 0) plain = false;
    }
    strlist_free(&raws);
    strlist_free(&vals);
    char *active_dir = plain ? dir_at_offset(cmd, start, cat_rewrite_dir) : NULL;
    char *tgt = active_dir ? plain_cat_target(seg, cmd, active_dir) : NULL;
    char *long_file = NULL;
    long long_lines = 0;
    if (tgt && !cat_rewrite_long && read_too_long(seg, cmd, active_dir, &long_file, &long_lines)) {
      free(long_file);
      free(tgt);
      tgt = NULL;
    }
    free(active_dir);
    if (tgt) {
      Buf out;
      buf_init(&out);
      buf_printf(&out, "bat -pp%s", seg + 3);
      repl = buf_take(&out);
      free(tgt);
    }
  }
  free(seg);
  return repl;
}

static bool cd_rewrite_in_scratch = false;

static bool has_following_cmd(const char *cmd, size_t pos) {
  while (cmd[pos] == ' ' || cmd[pos] == '\t') pos++;
  if (cmd[pos] == ';' || cmd[pos] == '\n') {
    pos++;
  } else if ((cmd[pos] == '&' && cmd[pos + 1] == '&') || (cmd[pos] == '|' && cmd[pos + 1] == '|')) {
    pos += 2;
  } else {
    return false;
  }
  while (cmd[pos] == ' ' || cmd[pos] == '\t' || cmd[pos] == '\n' || cmd[pos] == '\r') pos++;
  return cmd[pos] != '\0' && strchr(")};&|#", cmd[pos]) == NULL;
}

static char *rewrite_cd_at(const char *cmd, size_t start, size_t *end) {
  size_t len = *end - start;
  if (len <= 2 || strncmp(cmd + start, "cd", 2) != 0 || !isspace((unsigned char)cmd[start + 2])) return NULL;
  if (!has_following_cmd(cmd, *end)) return NULL;
  StrList raws, vals, tail;
  strlist_init(&raws);
  strlist_init(&vals);
  strlist_init(&tail);
  char *out = NULL;
  const char *dir_raw = NULL;
  const char *dir_val = NULL;
  bool end_opts = false;
  if (!split_tokens_q(cmd + start, len, &raws, &vals) || vals.len < 2 || strcmp(vals.items[0], "cd") != 0) goto done;
  for (size_t i = 1; i < raws.len; i++) {
    const char *raw = raws.items[i];
    const char *v = vals.items[i];
    if (tok_is_redirect(raw)) {
      strlist_push(&tail, xstrdup(raw));
      if (tok_is_bare_redirect(raw) && i + 1 < raws.len) strlist_push(&tail, xstrdup(raws.items[++i]));
      continue;
    }
    if (!end_opts && strcmp(v, "--") == 0) {
      end_opts = true;
      continue;
    }
    if (!end_opts && v[0] == '-' && v[1] != '\0') goto done;
    if (dir_raw != NULL) goto done;
    dir_raw = raw;
    dir_val = v;
  }
  if (!dir_raw || !dir_val[0]) goto done;
  Buf b;
  buf_init(&b);
  buf_put(&b, "z ");
  if (cd_rewrite_in_scratch && dir_val[0] != '/' && dir_val[0] != '~' && dir_val[0] != '-' &&
      strchr(dir_val, '/') == NULL && !strpbrk(dir_raw, "$`\\")) {
    buf_put(&b, "./");
  }
  buf_put(&b, dir_raw);
  for (size_t k = 0; k < tail.len; k++) buf_printf(&b, " %s", tail.items[k]);
  out = buf_take(&b);
done:
  strlist_free(&raws);
  strlist_free(&vals);
  strlist_free(&tail);
  return out;
}

static char *rewrite_cargo_at(const char *cmd, size_t start, size_t *end);

static char *rewrite_segments(char *cmd, SegRewriter rewriter, const char *label, StrList *rewrites) {
  for (;;) {
    bool changed = false;
    bool at_start = true;
    bool in_sq = false;
    bool in_dq = false;
    char paren_kind[64];
    size_t pdepth = 0;
    size_t i = 0;
    while (cmd[i]) {
      char c = cmd[i];
      if (in_sq) {
        if (c == '\'') in_sq = false;
        i++;
        continue;
      }
      if (in_dq) {
        if (c == '\\' && cmd[i + 1]) i++;
        else if (c == '"') in_dq = false;
        i++;
        continue;
      }
      if (c == '\\' && cmd[i + 1]) {
        i += 2;
        at_start = false;
        continue;
      }
      bool opens_quote = c == '\'' || c == '"';
      if (opens_quote && !(at_start && rewriter == rewrite_cargo_at)) {
        in_sq = c == '\'';
        in_dq = c == '"';
        at_start = false;
        i++;
        continue;
      }
      if (c == '(') {
        bool is_subst = (i > 0 && (cmd[i - 1] == '$' || cmd[i - 1] == '<' || cmd[i - 1] == '>'));
        if (pdepth < sizeof(paren_kind)) paren_kind[pdepth++] = is_subst ? 'S' : 'P';
        at_start = true;
        i++;
        continue;
      }
      if (c == ')') {
        char pk = (pdepth > 0) ? paren_kind[--pdepth] : 'P';
        if (pk == 'P') at_start = true;
        i++;
        continue;
      }
      if (strchr(";|&\n{", c) != NULL) {
        at_start = true;
        i++;
        continue;
      }
      if (isspace((unsigned char)c)) {
        i++;
        continue;
      }
      if (!at_start) {
        i++;
        continue;
      }

      size_t seg_end = segment_end(cmd, i);
      char *repl = rewriter(cmd, i, &seg_end);
      if (repl) {
        char *next = replace_span(cmd, (regoff_t)i, (regoff_t)seg_end, repl);
        free(repl);
        free(cmd);
        cmd = next;
        strlist_push_unique(rewrites, label);
        changed = true;
        break;
      }
      in_sq = c == '\'';
      in_dq = c == '"';
      at_start = false;
      i++;
    }
    if (!changed) break;
  }
  return cmd;
}

enum RmVerdict { RM_OK, RM_WIPE, RM_UNKNOWN };
enum { RM_DEPTH_MAX = 6, RM_VALUES_MAX = 64, RM_OPAQUE = 1 };

static bool rm_expand(const char *raw, const char *cmd, const char *base, int depth, StrList *out);

static size_t rm_paren_end(const char *s, size_t i) {
  int depth = 0;
  for (; s[i]; i++) {
    if (s[i] == '(') depth++;
    else if (s[i] == ')' && --depth == 0) return i;
  }
  return i;
}

static size_t rm_token_end(const char *s) {
  size_t i = 0;
  bool in_dq = false;
  while (s[i]) {
    char c = s[i];
    if (c == '\\' && s[i + 1]) {
      i += 2;
      continue;
    }
    if (c == '$' && s[i + 1] == '(') {
      i = rm_paren_end(s, i + 1);
      if (s[i]) i++;
      continue;
    }
    if (c == '"') {
      in_dq = !in_dq;
    } else if (!in_dq) {
      if (c == '\'') {
        const char *close = strchr(s + i + 1, '\'');
        if (!close) return strlen(s);
        i = (size_t)(close - s);
      } else if (isspace((unsigned char)c) || strchr(";&|)", c)) {
        break;
      }
    }
    i++;
  }
  return i;
}

static bool rm_at_word_start(const char *s, const char *p) {
  return p == s || isspace((unsigned char)p[-1]) || strchr(";&|(", p[-1]) != NULL;
}

static int rm_lookup(const char *name, const char *cmd, const char *base, int depth, StrList *out) {
  if (depth >= RM_DEPTH_MAX) return -1;
  size_t nlen = strlen(name);
  bool found = false;
  for (const char *p = strstr(cmd, name); p; p = strstr(p + 1, name)) {
    if (!rm_at_word_start(cmd, p)) continue;
    const char *after = p + nlen;
    if (*after == '=') {
      char *val = xstrdup_n(after + 1, rm_token_end(after + 1));
      bool ok = rm_expand(val, cmd, base, depth + 1, out);
      free(val);
      if (!ok) return -1;
      found = true;
      continue;
    }
    if (after[0] == '+' && after[1] == '=') return -1;
    const char *q = p;
    while (q > cmd && (q[-1] == ' ' || q[-1] == '\t')) q--;
    if (q == p || q - cmd < 3 || strncmp(q - 3, "for", 3) != 0 || !rm_at_word_start(cmd, q - 3)) continue;
    const char *w = after;
    while (*w == ' ' || *w == '\t') w++;
    if (w == after || strncmp(w, "in", 2) != 0 || !isspace((unsigned char)w[2])) return -1;
    w += 2;
    for (;;) {
      while (*w == ' ' || *w == '\t') w++;
      size_t len = rm_token_end(w);
      if (len == 0) break;
      char *word = xstrdup_n(w, len);
      bool ok = rm_expand(word, cmd, base, depth + 1, out);
      free(word);
      if (!ok) return -1;
      w += len;
    }
    found = true;
  }
  if (found) return 1;
  const char *env = strcmp(name, "PWD") == 0 ? base : getenv(name);
  if (!env || !env[0]) return 0;
  strlist_push(out, xstrdup(env));
  return 1;
}

static bool rm_append(StrList *vals, const StrList *tails) {
  if (vals->len * tails->len > RM_VALUES_MAX) return false;
  StrList next;
  strlist_init(&next);
  for (size_t i = 0; i < vals->len; i++) {
    for (size_t k = 0; k < tails->len; k++) {
      Buf b;
      buf_init(&b);
      buf_printf(&b, "%s%s", vals->items[i], tails->items[k]);
      strlist_push(&next, buf_take(&b));
    }
  }
  strlist_free(vals);
  *vals = next;
  return true;
}

static bool rm_append_text(StrList *vals, const char *text) {
  StrList one;
  strlist_init(&one);
  strlist_push(&one, xstrdup(text));
  bool ok = rm_append(vals, &one);
  strlist_free(&one);
  return ok;
}

static bool rm_is_mktemp(const char *s) {
  while (isspace((unsigned char)*s)) s++;
  return strncmp(s, "mktemp", 6) == 0 && (isspace((unsigned char)s[6]) || s[6] == ')' || s[6] == '\x60');
}

static bool rm_expand(const char *raw, const char *cmd, const char *base, int depth, StrList *out) {
  static const char opaque[] = { RM_OPAQUE, '\0' };
  StrList vals;
  strlist_init(&vals);
  strlist_push(&vals, xstrdup(""));
  bool ok = true;
  bool in_dq = false;
  size_t i = 0;
  if (raw[0] == '~') {
    const char *home = getenv("HOME");
    ok = home && home[0] && (raw[1] == '\0' || raw[1] == '/') && rm_append_text(&vals, home);
    i = 1;
  }
  while (ok && raw[i]) {
    char c = raw[i];
    if (c == '"') {
      in_dq = !in_dq;
      i++;
    } else if (c == '\'' && !in_dq) {
      const char *close = strchr(raw + i + 1, '\'');
      if (!close) {
        ok = false;
        break;
      }
      char *lit = xstrdup_n(raw + i + 1, (size_t)(close - raw) - i - 1);
      ok = rm_append_text(&vals, lit);
      free(lit);
      i = (size_t)(close - raw) + 1;
    } else if (c == '\x60') {
      const char *close = strchr(raw + i + 1, '\x60');
      ok = close && rm_is_mktemp(raw + i + 1) && rm_append_text(&vals, opaque);
      if (ok) i = (size_t)(close - raw) + 1;
    } else if (c == '$' && raw[i + 1] == '(') {
      size_t end = rm_paren_end(raw, i + 1);
      ok = raw[end] && rm_is_mktemp(raw + i + 2) && rm_append_text(&vals, opaque);
      i = end + 1;
    } else if (c == '$') {
      bool braced = raw[i + 1] == '{';
      size_t start = i + 1 + braced;
      size_t end = start;
      while (isalnum((unsigned char)raw[end]) || raw[end] == '_') end++;
      if (end == start || isdigit((unsigned char)raw[start])) {
        ok = false;
        break;
      }
      bool required = false;
      size_t next = end;
      if (braced) {
        const char *close = strchr(raw + end, '}');
        required = strncmp(raw + end, ":?", 2) == 0;
        if (!close || (raw[end] != '}' && !required)) {
          ok = false;
          break;
        }
        next = (size_t)(close - raw) + 1;
      }
      char *name = xstrdup_n(raw + start, end - start);
      StrList tails;
      strlist_init(&tails);
      int hit = rm_lookup(name, cmd, base, depth, &tails);
      free(name);
      if (hit == 1) ok = rm_append(&vals, &tails);
      else ok = required && rm_append_text(&vals, opaque);
      strlist_free(&tails);
      i = next;
    } else {
      if (c == '\\' && raw[i + 1]) c = raw[++i];
      char lit[2] = { c, '\0' };
      ok = rm_append_text(&vals, lit);
      i++;
    }
  }
  for (size_t k = 0; ok && k < vals.len; k++) strlist_push(out, xstrdup(vals.items[k]));
  strlist_free(&vals);
  return ok;
}

static bool rm_split_path(const char *path, StrList *parts) {
  for (const char *p = path; *p;) {
    size_t len = strcspn(p, "/");
    if (len == 2 && strncmp(p, "..", 2) == 0) {
      if (parts->len == 0) return false;
      free(parts->items[--parts->len]);
    } else if (len > 0 && !(len == 1 && p[0] == '.')) {
      strlist_push(parts, xstrdup_n(p, len));
    }
    p += len;
    if (*p == '/') p++;
  }
  return true;
}

static void rm_drop_private(StrList *parts) {
  if (parts->len < 2 || strcasecmp(parts->items[0], "private") != 0) return;
  const char *second = parts->items[1];
  if (strcasecmp(second, "tmp") != 0 && strcasecmp(second, "var") != 0 && strcasecmp(second, "etc") != 0) return;
  free(parts->items[0]);
  memmove(parts->items, parts->items + 1, (parts->len - 1) * sizeof(char *));
  parts->len--;
}

static bool rm_is_glob(const char *s) {
  return strpbrk(s, "*?[{") != NULL;
}

static enum RmVerdict rm_judge(const char *path, const char *base) {
  if (!path[0]) return RM_OK;
  bool floating = path[0] == RM_OPAQUE || (path[0] != '/' && !base);
  Buf full;
  buf_init(&full);
  if (path[0] == '/' || floating) buf_put(&full, path);
  else buf_printf(&full, "%s/%s", base, path);

  StrList parts, home;
  strlist_init(&parts);
  strlist_init(&home);
  bool inside = rm_split_path(full.data, &parts);
  buf_free(&full);
  while (parts.len > 0) {
    const char *last = parts.items[parts.len - 1];
    if (!strpbrk(last, "*?") || strspn(last, "*?.,{}[]!^") != strlen(last)) break;
    free(parts.items[--parts.len]);
  }

  enum RmVerdict verdict = RM_OK;
  if (floating) {
    if (!inside || parts.len == 0) verdict = RM_UNKNOWN;
  } else {
    rm_drop_private(&parts);
    const char *home_dir = getenv("HOME");
    if (home_dir) rm_split_path(home_dir, &home);
    rm_drop_private(&home);
    if (parts.len <= 1 || rm_is_glob(parts.items[0])) {
      verdict = RM_WIPE;
    } else if (home.len > 0) {
      size_t same = 0;
      while (same < parts.len && same < home.len &&
             (rm_is_glob(parts.items[same]) || strcasecmp(parts.items[same], home.items[same]) == 0)) {
        same++;
      }
      if (same == parts.len) verdict = RM_WIPE;
      else if (same == home.len && (parts.len == same + 1 || rm_is_glob(parts.items[same]))) verdict = RM_WIPE;
    }
  }
  strlist_free(&parts);
  strlist_free(&home);
  return verdict;
}

static char *rm_next_base(const char *verb, const char *raw_arg, const char *cmd, char *base) {
  char *next = NULL;
  StrList vals;
  strlist_init(&vals);
  if (!raw_arg) {
    const char *home = getenv("HOME");
    if (home) next = xstrdup(home);
  } else if (strcmp(raw_arg, "-") != 0 && rm_expand(raw_arg, cmd, base, 0, &vals) && vals.len == 1) {
    const char *dir = vals.items[0];
    if (dir[0] == '/') {
      next = xstrdup(dir);
    } else if (base && dir[0] && dir[0] != RM_OPAQUE) {
      Buf b;
      buf_init(&b);
      buf_printf(&b, "%s/%s", base, dir);
      struct stat st;
      if (strcmp(verb, "z") == 0 && (stat(b.data, &st) != 0 || !S_ISDIR(st.st_mode))) buf_free(&b);
      else next = buf_take(&b);
    }
  }
  strlist_free(&vals);
  free(base);
  return next;
}

static enum RmVerdict rm_judge_operand(const char *raw, const char *cmd, const char *base) {
  if (strstr(raw, "{}") != NULL) return RM_UNKNOWN;
  StrList vals;
  strlist_init(&vals);
  enum RmVerdict verdict = rm_expand(raw, cmd, base, 0, &vals) ? RM_OK : RM_UNKNOWN;
  for (size_t i = 0; i < vals.len && verdict == RM_OK; i++) verdict = rm_judge(vals.items[i], base);
  strlist_free(&vals);
  return verdict;
}

static bool rm_skips_word(const char *w) {
  static const char *const words[] = { "do", "then", "else", "{", "!", "sudo", "command", "env", "nohup", "time", "exec", "xargs", NULL };
  if (str_in(w, words) || w[0] == '-') return true;
  size_t digits = strspn(w, "0123456789");
  return (digits > 0 && !w[digits]) || is_assignment(w);
}

static bool denies_recursive_rm(const StrList *segs, const char *cmd, const char *cwd, Buf *deny_out) {
  char *base = cwd && cwd[0] == '/' ? xstrdup(cwd) : NULL;
  bool denied = false;
  for (size_t s = 0; s < segs->len && !denied; s++) {
    StrList raws, vals, operands;
    strlist_init(&raws);
    strlist_init(&vals);
    strlist_init(&operands);
    bool whole = split_tokens_q(segs->items[s], strlen(segs->items[s]), &raws, &vals);
    size_t k = 0;
    while (k < vals.len && rm_skips_word(vals.items[k])) k++;
    const char *verb = k < vals.len ? vals.items[k] : "";
    const char *slash = strrchr(verb, '/');
    if (slash) verb = slash + 1;
    bool is_rm = strcmp(verb, "rm") == 0;
    bool is_cd = strcmp(verb, "cd") == 0 || strcmp(verb, "z") == 0 || strcmp(verb, "pushd") == 0;
    bool recursive = false;
    bool options = true;
    for (size_t t = k + 1; (is_rm || is_cd) && t < raws.len; t++) {
      char *raw = raws.items[t];
      const char *val = vals.items[t];
      if (tok_is_redirect(raw)) {
        if (tok_is_bare_redirect(raw)) t++;
        continue;
      }
      if (raw[0] == '&' || strcmp(raw, "}") == 0) continue;
      size_t len = strlen(raw);
      bool closes = false;
      while (len > 0 && strchr(raw, '(') == NULL && (raw[len - 1] == ')' || raw[len - 1] == '&')) {
        closes = true;
        raw[--len] = '\0';
      }
      if (options && strcmp(val, "--") == 0) {
        options = false;
      } else if (options && val[0] == '-' && val[1]) {
        if (val[1] == '-' ? strncmp(val, "--recursive", 11) == 0 : strpbrk(val, "rR") != NULL) recursive = true;
      } else if (len > 0) {
        strlist_push(&operands, xstrdup(raw));
      }
      if (closes) break;
    }
    if (is_cd) {
      base = rm_next_base(verb, operands.len ? operands.items[0] : NULL, cmd, base);
    } else if (strcmp(verb, "popd") == 0) {
      free(base);
      base = NULL;
    } else if (is_rm && recursive) {
      enum RmVerdict verdict = whole && operands.len > 0 ? RM_OK : RM_UNKNOWN;
      const char *shown = "a piped or substituted path";
      for (size_t t = 0; t < operands.len && verdict == RM_OK; t++) {
        shown = operands.items[t];
        verdict = rm_judge_operand(shown, cmd, base);
      }
      if (verdict == RM_WIPE) {
        buf_printf(deny_out,
                   "Recursive rm of %s denied: it would delete /, the home directory, or a direct child of either. "
                   "Name a deeper path, or ask the user to run it.",
                   shown);
      } else if (verdict == RM_UNKNOWN) {
        buf_printf(deny_out,
                   "Recursive rm of %s denied: shell-guard cannot resolve it. Write the path literally, or as "
                   "\"${VAR:?}\". A fresh D=$(mktemp -d) needs no rm first.",
                   shown);
      }
      denied = verdict != RM_OK;
    }
    strlist_free(&raws);
    strlist_free(&vals);
    strlist_free(&operands);
  }
  free(base);
  return denied;
}

static int run_shell_guard_core(const JVal *root, const char *orig_cmd, bool enforce_cosmetic, bool codex_mode, Buf *deny_out, char **rewritten_cmd, Buf *rewrite_json);
static int run_secret_read_guard_cmd(const char *cmd, const char *cwd, bool code_mode, Buf *deny_out);

static char *typed_cmd = NULL;

static char *join_continuations(char *s) {
  if (strstr(s, "\\\n") == NULL) return NULL;
  char *typed = xstrdup(s);
  scan_shell_text(s, true, NULL);
  return typed;
}

static bool denies_typed_rm(const char *cwd, Buf *deny_out) {
  if (!typed_cmd) return false;
  char *text = strip_heredocs(typed_cmd);
  StrList segs;
  strlist_init(&segs);
  extract_segments(text, false, &segs);
  bool denied = denies_recursive_rm(&segs, text, cwd, deny_out);
  strlist_free(&segs);
  free(text);
  return denied;
}

typedef struct {
  const JVal *root;
  const char *dir;
  bool enforce_cosmetic;
  bool codex_mode;
  bool rewrites_on;
  StrList *rewrites;
  Buf *deny_out;
  int rc;
} WrapScan;

static WrapScan wrap_scan;
static StrList *nested_rewrites = NULL;
static StrList outline_notes;
static bool nudge_on = false;
static bool guard_bodies_fully = false;
static const char *wrapping_cmd = NULL;
static bool swaps_land = true;
static bool shim_lands = false;
static bool needs_shim = false;

static bool nudge(const char *next_time) {
  if (!nudge_on) return false;
  Buf note;
  buf_init(&note);
  buf_printf(&note, "shell-guard left this command as typed. Next time %s", next_time);
  strlist_push_unique(&outline_notes, note.data);
  buf_free(&note);
  return true;
}

static const char *jj_read_form(const StrList *words, size_t sub_at, bool other_dir) {
  const char *sub = words->items[sub_at];
  if (strcmp(sub, "status") == 0) return other_dir ? "'jj -R DIR st'" : "'jj st'";
  if (strcmp(sub, "ls-tree") == 0)
    return other_dir ? "'jj -R DIR file list -r REV root:PATH'" : "'jj file list -r REV DIR'";
  if (strcmp(sub, "log") == 0) {
    for (size_t i = sub_at + 1; i < words->len; i++) {
      const char *w = words->items[i];
      if (w[0] == '-' && w[1] && strchr("SGL", w[1])) return NULL;
    }
    return other_dir ? "'jj -R DIR log -r ::@ -n N'" : "'jj log -r ::@ -n N'";
  }
  if (strcmp(sub, "diff") == 0) {
    if (git_words_have(words, sub_at + 1, "--check")) return NULL;
    return other_dir ? "'jj -R DIR diff', or 'jj -R DIR diff --from A --to B'"
                     : "'jj diff', or 'jj diff --from A --to B'";
  }
  if (strcmp(sub, "show") == 0) {
    for (size_t i = sub_at + 1; i < words->len; i++) {
      const char *w = words->items[i];
      if (w[0] != '-' && strchr(w, ':'))
        return other_dir ? "'jj -R DIR file show -r REV root:PATH'" : "'jj file show -r REV FILE'";
    }
    return other_dir ? "'jj -R DIR show REV'" : "'jj show REV'";
  }
  return NULL;
}

static void nudge_git_read(const StrList *words, size_t sub_at, const char *git_dir, bool other_dir, bool in_repl) {
  if (!nudge_on || sub_at >= words->len) return;
  bool in_jj = in_jj_workspace(git_dir);
  Buf tip;
  buf_init(&tip);
  if (strcmp(words->items[sub_at], "grep") == 0) {
    buf_printf(&tip, "search with %s'bgrep -n PAT DIR'%s",
               in_repl && !other_dir ? "tools.mcp__fff__multi_grep({patterns, constraints}) or " : "",
               !in_jj      ? ". Keep git grep for another revision."
               : other_dir ? ", or another revision with 'jj -R DIR file search -n -r REV -p PAT root:PATH'."
                           : ", or another revision with 'jj file search -n -r REV -p PAT DIR'.");
  } else if (in_jj) {
    const char *form = jj_read_form(words, sub_at, other_dir);
    if (form) buf_printf(&tip, "use %s.", form);
  }
  if (tip.len) nudge(tip.data);
  buf_free(&tip);
}

static bool names_escape(const char *cmd, const char *escape) {
  return strstr(cmd, escape) != NULL || (wrapping_cmd && strstr(wrapping_cmd, escape) != NULL);
}

static bool raw_is_literal(const char *raw) {
  bool in_sq = false;
  for (size_t i = 0; raw[i]; i++) {
    if (in_sq) {
      if (raw[i] == '\'') in_sq = false;
    } else if (raw[i] == '\\' && raw[i + 1]) {
      i++;
    } else if (raw[i] == '"') {
      for (i++; raw[i] && raw[i] != '"'; i++) {
        if (raw[i] == '\\' && raw[i + 1]) i++;
        else if (raw[i] == '$' || raw[i] == '`') return false;
      }
      if (!raw[i]) return false;
    } else if (raw[i] == '\'') {
      in_sq = true;
    } else if (raw[i] == '$' || raw[i] == '`') {
      return false;
    }
  }
  return true;
}

static bool is_shell_name(const char *v) {
  return match_exact_re(v, "^([^[:space:]]*/)?(ba|z|da)?sh$");
}

static size_t shell_body_index(const StrList *vals) {
  size_t i = skip_cmd_wrappers(vals);
  if (i + 1 < vals->len && strcmp(vals->items[i], "timeout") == 0) i += 2;
  if (i >= vals->len || !is_shell_name(vals->items[i])) return 0;
  for (i++; i < vals->len && vals->items[i][0] == '-'; i++) {
    if (strcmp(vals->items[i], "-o") == 0) i++;
    else if (vals->items[i][1] != '-' && strchr(vals->items[i], 'c')) return i + 1 < vals->len ? i + 1 : 0;
  }
  return 0;
}

static int guard_nested_code(const WrapScan *outer, const char *cmd, const char *dir, char *body, const char *reads,
                             StrList *inner, char **next, Buf *json) {
  StrList *outer_rewrites = nested_rewrites;
  const char *outer_dir = nested_dir;
  const char *outer_cmd = wrapping_cmd;
  char *outer_typed = typed_cmd;
  bool outer_land = swaps_land;
  swaps_land = swaps_land && next != NULL;
  if (!wrapping_cmd) wrapping_cmd = cmd;
  typed_cmd = join_continuations(body);
  bool code_mode = is_code_mode_call(outer->root);
  nested_dir = dir;
  nested_rewrites = inner;
  int rc = 0;
  if (guard_bodies_fully) {
    rc = run_search_guard_cmd(body, dir, code_mode, outer->deny_out);
    if (rc == 0 && !outer->codex_mode) rc = run_secret_read_guard_cmd(reads ? reads : body, dir, code_mode, outer->deny_out);
    if (rc == 0 && !outer->codex_mode) rc = run_secret_read_guard_cmd(typed_cmd, dir, code_mode, outer->deny_out);
  }
  if (rc == 0) rc = run_shell_guard_core(outer->root, body, outer->enforce_cosmetic, outer->codex_mode, outer->deny_out, next, json);
  if (rc == 0 && guard_bodies_fully) rc = run_pr_body_guard_cmd(next && *next ? *next : body, dir, outer->deny_out);
  free(typed_cmd);
  typed_cmd = outer_typed;
  nested_dir = outer_dir;
  wrapping_cmd = outer_cmd;
  nested_rewrites = outer_rewrites;
  swaps_land = outer_land;
  return rc;
}

static char *space_redirects(const char *s, size_t len) {
  Buf out;
  buf_init(&out);
  buf_put(&out, "");
  char quote = '\0';
  for (size_t i = 0; i < len; i++) {
    char c = s[i];
    if (c == '\\' && quote != '\'' && i + 1 < len) {
      buf_putc(&out, c);
      c = s[++i];
    } else if (quote) {
      if (c == quote) quote = '\0';
    } else if (c == '\'' || c == '"') {
      quote = c;
    } else if ((c == '<' || c == '>') && i > 0 && !isdigit((unsigned char)s[i - 1]) && !strchr("<>&", s[i - 1])) {
      buf_putc(&out, ' ');
    }
    buf_putc(&out, c);
  }
  return buf_take(&out);
}

typedef enum { ROLE_OTHER, ROLE_STDIN_SHELL, ROLE_CODE_ARG, ROLE_EVAL, ROLE_SOURCE, ROLE_PASS, ROLE_PRINT, ROLE_FILTER } ShellRole;

static ShellRole shell_role_of(const StrList *raws, const StrList *vals) {
  static const char *const leads[] = { "sudo", "time", "nohup", "exec", "command", "builtin", "env", "nice", "timeout",
                                       "stdbuf", "caffeinate", "if", "then", "do", "else", "elif", "while", "until", "!", "{", NULL };
  static const char *const passes[] = { "cat", "tee", NULL };
  static const char *const prints[] = { "echo", "printf", NULL };
  static const char *const filters[] = { "sed", "grep", "tr", "head", "tail", "envsubst", NULL };
  static const char *const stdin_paths[] = { "-", "/dev/stdin", "/dev/fd/0", "/proc/self/fd/0", NULL };
  static const char *const valued[] = { "-o", "-O", "+o", "+O", "--rcfile", "--init-file", NULL };
  bool led = false;
  bool takes_value = false;
  const char *name = NULL;
  bool sources = false;
  for (size_t i = 0; i < vals->len; i++) {
    const char *raw = raws->items[i];
    const char *v = vals->items[i];
    if (tok_is_redirect(raw) && strncmp(raw, "<(", 2) != 0) {
      if (tok_is_bare_redirect(raw) || strcmp(raw, "<<-") == 0) i++;
      continue;
    }
    if (!name) {
      const char *slash = strrchr(v, '/');
      const char *base = slash ? slash + 1 : v;
      bool known = is_shell_name(v) || str_in(base, passes) || str_in(base, prints);
      if (is_assignment(v) || str_in(v, leads)) {
        led = true;
        takes_value = strcmp(v, "timeout") == 0;
      } else if (led && v[0] == '-') {
        takes_value = true;
      } else if (led && takes_value && !known) {
        takes_value = false;
      } else if (strcmp(v, "eval") == 0) {
        return ROLE_EVAL;
      } else if (str_in(base, passes)) {
        return ROLE_PASS;
      } else if (str_in(base, prints)) {
        return ROLE_PRINT;
      } else if (str_in(base, filters)) {
        return ROLE_FILTER;
      } else {
        sources = strcmp(v, ".") == 0 || strcmp(v, "source") == 0;
        if (!sources && !is_shell_name(v)) return ROLE_OTHER;
        name = v;
      }
      continue;
    }
    if (str_in(v, stdin_paths)) return ROLE_STDIN_SHELL;
    if (sources || (v[0] != '-' && v[0] != '+')) return ROLE_OTHER;
    if (str_in(v, valued)) {
      i++;
    } else if (v[0] == '-' && v[1] != '-') {
      if (strchr(v, 'c')) return i + 1 == vals->len ? ROLE_CODE_ARG : ROLE_OTHER;
      if (strchr(v, 's')) return ROLE_STDIN_SHELL;
    }
  }
  if (!name) return ROLE_OTHER;
  return sources ? ROLE_SOURCE : ROLE_STDIN_SHELL;
}

static ShellRole shell_role(const char *s, size_t len) {
  char *spaced = space_redirects(s, len);
  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  ShellRole role = split_tokens_q(spaced, strlen(spaced), &raws, &vals) ? shell_role_of(&raws, &vals) : ROLE_OTHER;
  strlist_free(&raws);
  strlist_free(&vals);
  free(spaced);
  return role;
}

static bool output_is_evaluated(const char *s, const Nest *nest) {
  size_t k = nest->depth;
  while (k > 0 && nest->kinds[k] != 'S' && nest->kinds[k] != 'B') k--;
  if (k == 0) return false;
  size_t end = nest->opens[nest->kinds[k - 1] == 'D' ? k - 1 : k];
  size_t start = nest->starts[k - 1];
  if (end < start) return false;
  ShellRole role = shell_role(s + start, end - start);
  if (s[nest->opens[k]] == '<') return role == ROLE_STDIN_SHELL || role == ROLE_SOURCE;
  if (role == ROLE_STDIN_SHELL) {
    while (end > start && isspace((unsigned char)s[end - 1])) end--;
    return end - start > 3 && strncmp(s + end - 3, "<<<", 3) == 0;
  }
  return role == ROLE_CODE_ARG || role == ROLE_EVAL;
}

static size_t simple_command_end(const char *s, size_t start) {
  size_t end = segment_end(s, start);
  while (s[end] == '&' && (s[end + 1] == '>' || (end > start && strchr("<>", s[end - 1])))) end = segment_end(s, end + 1);
  return end;
}

static ShellRole pipeline_reader(const char *text, size_t end) {
  for (;;) {
    end += strspn(text + end, " \t");
    if (text[end] != '|' || text[end + 1] == '|') return ROLE_PASS;
    size_t at = end + 1 + (text[end + 1] == '&');
    at += strspn(text + at, " \t\n(");
    end = simple_command_end(text, at);
    ShellRole role = shell_role(text + at, end - at);
    if (role != ROLE_PASS && role != ROLE_FILTER) return role;
  }
}

static bool shell_runs_text(const char *text, const ShellText *doc) {
  size_t end = simple_command_end(text, doc->start);
  ShellRole role = shell_role(text + doc->start, end - doc->start);
  if (role == ROLE_STDIN_SHELL && !doc->printed) return true;
  if (role != (doc->printed ? ROLE_PRINT : ROLE_PASS)) return false;
  if (doc->evaluated) return true;
  role = pipeline_reader(text, end);
  for (size_t i = 0; i < doc->exit_count && role == ROLE_PASS; i++) {
    role = pipeline_reader(text, simple_command_end(text, doc->exits[i]));
  }
  return role == ROLE_STDIN_SHELL;
}

static void render_printf(Buf *out, const StrList *args) {
  const char *format = args->len ? args->items[0] : "";
  size_t next = 1;
  for (;;) {
    size_t first = next;
    Buf literal;
    buf_init(&literal);
    for (const char *p = format; *p; p++) {
      if (*p == '\\' && p[1]) {
        buf_putc(&literal, *p++);
        buf_putc(&literal, *p);
      } else if (*p == '%' && p[1] == '%') {
        buf_putc(&literal, *p++);
      } else if (*p == '%') {
        if (literal.len) put_escapes(out, literal.data, true);
        buf_free(&literal);
        p += 1 + strspn(p + 1, "-+ #0123456789.");
        const char *arg = next < args->len ? args->items[next++] : "";
        if (*p == 'b') put_escapes(out, arg, false);
        else buf_put(out, arg);
        if (!*p) break;
      } else {
        buf_putc(&literal, *p);
      }
    }
    if (literal.len) put_escapes(out, literal.data, true);
    buf_free(&literal);
    if (next == first || next >= args->len) return;
  }
}

static void read_printed_text(const char *s, size_t len, Buf *plain, Buf *escaped) {
  char *spaced = space_redirects(s, len);
  StrList raws, vals, args;
  strlist_init(&raws);
  strlist_init(&vals);
  strlist_init(&args);
  bool named = false;
  bool formats = false;
  bool options = true;
  if (split_tokens_q(spaced, strlen(spaced), &raws, &vals)) {
    for (size_t i = 0; i < vals.len; i++) {
      const char *raw = raws.items[i];
      const char *v = vals.items[i];
      const char *slash = strrchr(v, '/');
      const char *base = slash ? slash + 1 : v;
      if (tok_is_redirect(raw)) {
        if (tok_is_bare_redirect(raw)) i++;
      } else if (!named) {
        formats = strcmp(base, "printf") == 0;
        named = formats || strcmp(base, "echo") == 0;
      } else if (options && (formats ? strcmp(v, "--") == 0 : v[0] == '-' && v[1] && v[1 + strspn(v + 1, "neE")] == '\0')) {
        continue;
      } else {
        options = false;
        Buf word;
        buf_init(&word);
        buf_put(&word, "");
        if (strncmp(raw, "$'", 2) == 0) put_escapes(&word, v + 1, true);
        else buf_put(&word, v);
        strlist_push(&args, buf_take(&word));
      }
    }
  }
  if (formats) {
    render_printf(plain, &args);
  } else {
    for (size_t i = 0; i < args.len; i++) buf_printf(plain, i ? " %s" : "%s", args.items[i]);
    if (plain->len) put_escapes(escaped, plain->data, false);
  }
  strlist_free(&raws);
  strlist_free(&vals);
  strlist_free(&args);
  free(spaced);
}

static char *expand_heredoc_escapes(const char *body) {
  Buf out;
  buf_init(&out);
  buf_put(&out, "");
  for (size_t i = 0; body[i]; i++) {
    if (body[i] == '\\' && body[i + 1] && strchr("\\$\x60", body[i + 1])) i++;
    buf_putc(&out, body[i]);
  }
  return buf_take(&out);
}

static size_t substitution_end(const char *s, size_t at, int depth) {
  bool in_dq = false;
  size_t parens = 1;
  if (depth > 256) return at + strlen(s + at);
  while (s[at]) {
    char c = s[at];
    if (c == '\\' && s[at + 1]) {
      at++;
    } else if (c == '"') {
      in_dq = !in_dq;
    } else if (in_dq) {
      if (c == '$' && s[at + 1] == '(') at = substitution_end(s, at + 2, depth + 1);
    } else if (c == '\'') {
      at += 1 + strcspn(s + at + 1, "'");
    } else if (c == '(') {
      parens++;
    } else if (c == ')' && --parens == 0) {
      return at;
    }
    if (s[at]) at++;
  }
  return at;
}

static void collect_substitutions(const char *body, Buf *code, Buf *wrapped) {
  for (size_t i = 0; body[i]; i++) {
    Buf one;
    buf_init(&one);
    bool has_case = false;
    if (body[i] == '\\' && body[i + 1]) {
      i++;
      continue;
    }
    if (body[i] == '\x60') {
      for (i++; body[i] && body[i] != '\x60'; i++) {
        if (body[i] == '\\' && body[i + 1] && strchr("\\$\x60", body[i + 1])) i++;
        buf_putc(&one, body[i]);
      }
    } else if (body[i] == '$' && body[i + 1] == '(') {
      size_t start = i + 2;
      size_t end = substitution_end(body, start, 0);
      if (body[start] == '(' && end > start && body[end] && body[end - 1] == ')') {
        i = start;
        continue;
      }
      buf_put_n(&one, body + start, end - start);
      has_case = one.data && strstr(one.data, "case ");
      const char *last = has_case ? strrchr(body + end, ')') : NULL;
      if (last && last > body + end) {
        buf_put_n(&one, body + end, (size_t)(last - (body + end)));
        end = (size_t)(last - body);
      }
      i = end;
    }
    if (one.len) {
      buf_printf(code, "%s\n", one.data);
      buf_printf(wrapped, has_case ? "%s\n" : ": \"$(%s\n)\"\n", one.data);
    }
    buf_free(&one);
    if (!body[i]) break;
  }
}

static int guard_fed_code(const WrapScan *outer, const char *cmd) {
  static int depth = 0;
  if (depth >= 8) {
    buf_put(outer->deny_out, "Shell code nested more than 8 levels denied.");
    return 2;
  }
  depth++;
  char *text = xstrdup(cmd);
  ShellTextList docs = { NULL, 0 };
  scan_shell_text(text, false, &docs);
  int rc = 0;
  for (size_t i = 0; i < docs.len; i++) {
    ShellText *doc = &docs.items[i];
    char *dir = NULL;
    if (rc == 0 && shell_runs_text(text, doc)) {
      dir = dir_at_offset(text, doc->start, outer->dir);
      Buf escaped;
      buf_init(&escaped);
      if (doc->printed) read_printed_text(text + doc->start, simple_command_end(text, doc->start) - doc->start, &doc->body, &escaped);
      char *body = doc->quoted ? xstrdup(doc->body.data) : expand_heredoc_escapes(doc->body.data);
      if (escaped.len && strcmp(escaped.data, body) != 0) {
        rc = guard_nested_code(outer, cmd, dir, escaped.data, NULL, NULL, NULL, NULL);
      }
      if (rc == 0) rc = guard_nested_code(outer, cmd, dir, body, NULL, NULL, NULL, NULL);
      free(body);
      buf_free(&escaped);
    }
    if (rc == 0 && !doc->quoted) {
      Buf code, wrapped;
      buf_init(&code);
      buf_init(&wrapped);
      collect_substitutions(doc->body.data, &code, &wrapped);
      if (wrapped.len) {
        if (!dir) dir = dir_at_offset(text, doc->start, outer->dir);
        rc = guard_nested_code(outer, cmd, dir, wrapped.data, code.data, NULL, NULL, NULL);
      }
      buf_free(&code);
      buf_free(&wrapped);
    }
    free(dir);
    free(doc->exits);
    buf_free(&doc->body);
  }
  free(docs.items);
  free(text);
  depth--;
  return rc;
}

static char *rewrite_wrapped_at(const char *cmd, size_t start, size_t *end) {
  if (wrap_scan.rc != 0) return NULL;
  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  char *out = NULL;
  size_t at = split_tokens_q(cmd + start, *end - start, &raws, &vals) ? shell_body_index(&vals) : 0;
  if (at) {
    WrapScan outer = wrap_scan;
    char *body = vals.items[at];
    StrList inner;
    strlist_init(&inner);
    Buf json;
    buf_init(&json);
    char *next = NULL;
    char *dir = dir_at_offset(cmd, start, outer.dir);
    bool outer_land = swaps_land;
    swaps_land = swaps_land && outer.rewrites_on && raw_is_literal(raws.items[at]);
    int rc = guard_nested_code(&outer, cmd, dir, body, NULL, &inner, &next, &json);
    swaps_land = outer_land;
    wrap_scan = outer;
    wrap_scan.rc = rc;
    if (rc == 0 && next && outer.rewrites_on && raw_is_literal(raws.items[at])) {
      size_t body_at = start;
      for (size_t k = 0; k <= at; k++) {
        while (isspace((unsigned char)cmd[body_at])) body_at++;
        if (k < at) body_at += strlen(raws.items[k]);
      }
      size_t body_end = body_at + strlen(raws.items[at]);
      Buf o;
      buf_init(&o);
      buf_put_n(&o, cmd + start, body_at - start);
      sh_quote_into(&o, next);
      buf_put_n(&o, cmd + body_end, *end - body_end);
      out = buf_take(&o);
      for (size_t k = 0; k < inner.len; k++) strlist_push_unique(outer.rewrites, inner.items[k]);
    }
    free(next);
    free(dir);
    buf_free(&json);
    strlist_free(&inner);
  }
  strlist_free(&raws);
  strlist_free(&vals);
  return out;
}

static char *note_outline_at(const char *cmd, size_t start, size_t *end) {
  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  char *dir = NULL;
  if (!split_tokens_q(cmd + start, *end - start, &raws, &vals)) goto done;
  size_t i = skip_cmd_wrappers(&vals);
  if (i >= vals.len || !match_exact_re(vals.items[i], "^(b|e|f)?grep$")) goto done;
  bool declares = false;
  for (i++; i < vals.len; i++) {
    const char *v = vals.items[i];
    if (tok_is_redirect(raws.items[i])) break;
    if (!declares) {
      if (match_exact_re(v, "^-[A-Za-z]*[clqLrR]")) goto done;
      declares = match_exact_re(v,
                                "^\\^(\\[\\[:space:\\]\\][*+]|\\\\s[*+]|[^A-Za-z])*"
                                "(static|typedef|struct|enum|interface|class|function|func|def|fn|pub|export|impl|const)([|)\\\\]|$)");
      continue;
    }
    if (v[0] == '-' || strchr(v, '$') || !match_exact_re(v, "\\.(c|h|cc|cpp|m|mm|ts|tsx|js|jsx|mjs|swift|py|go|rs|zig|java|kt|rb)$")) continue;
    if (!dir) dir = dir_at_offset(cmd, start, wrap_scan.dir);
    const char *home = getenv("HOME");
    char *path = expand_shell_path(dir, v, home);
    struct stat st;
    long lines = path && stat(path, &st) == 0 && S_ISREG(st.st_mode) ? count_file_lines(path) : 0;
    free(path);
    if (lines <= 300) continue;
    Buf note;
    buf_init(&note);
    buf_printf(&note, "%s has %ld lines: outline it with ", v, lines);
    if (match_exact_re(v, "\\.(tsx?|swift)$")) buf_printf(&note, "'vesalius outline %s --repo REPO'", v);
    else buf_printf(&note, "'codedb REPO outline %s'", v);
    strlist_push_unique(&outline_notes, note.data);
    buf_free(&note);
  }
done:
  free(dir);
  strlist_free(&raws);
  strlist_free(&vals);
  return NULL;
}

#define MBX_SHIM_DIR "/Library/Application Support/mbx/bin"
#define MBX_SHIM_PATH "PATH=\"$HOME" MBX_SHIM_DIR ":$PATH\""

typedef struct {
  size_t start;
  size_t end;
  char *dir;
  char *toolchain;
  bool swaps;
  bool shim_takes;
  bool private_target;
} RustBuild;

static void rust_build_free(RustBuild *b) {
  free(b->dir);
  free(b->toolchain);
}

static size_t token_offset(const char *s, const StrList *raws, size_t index) {
  size_t at = 0;
  for (size_t k = 0; k <= index; k++) {
    while (isspace((unsigned char)s[at])) at++;
    if (k < index) at += strlen(raws->items[k]);
  }
  return at;
}

static char *cargo_dir(const char *raw, const char *val) {
  bool literal = raw_is_literal(raw);
  bool quoted = !literal && raw[0] == '"';
  const char *from = literal ? val : raw + quoted;
  size_t tail = strlen("/cargo") + quoted;
  size_t n = strlen(from);
  if (n <= tail || strncmp(from + n - tail, "/cargo", strlen("/cargo")) != 0) return NULL;
  bool home = strncmp(raw, "~/", 2) == 0;
  char *path = xstrdup_n(from + home, n - tail - home);
  if ((path[0] != '/' && (literal || path[0] != '$')) || strpbrk(path, literal ? "\"\\$`" : "'\"\\`(")) {
    free(path);
    return NULL;
  }
  if (!home) return path;
  Buf out;
  buf_init(&out);
  buf_printf(&out, "$HOME%s", path);
  free(path);
  return buf_take(&out);
}

static bool find_rust_build(const char *seg, size_t len, const char *tool, RustBuild *b) {
  static const char *const leads[] = { "do", "then", "else", "if", "elif", "while", "until", "!", "sudo", "time", "nohup", "exec",
                                       "command", "builtin", "env", "nice", "caffeinate", "timeout", "gtimeout", "xargs", NULL };
  static const char *const lead_values[] = { "-u", "-C", "-I", "-s", NULL };
  static const char *const cargo_values[] = { "--config", "--color", "-C", "-Z", NULL };
  static const char *const builds[] = { "build", "b", "check", "c", "test", "t", "run", "r", "bench", "clippy", "doc", "d", "fix",
                                        "rustc", "rustdoc", "install", "nextest", "package", "publish", NULL };
  StrList raws, vals;
  strlist_init(&raws);
  strlist_init(&vals);
  split_tokens_q(seg, len, &raws, &vals);
  bool found = false;
  bool led = false;
  bool launched = false;
  bool by_rustup = false;
  *b = (RustBuild){ 0 };
  size_t i = 0;
  for (; i < vals.len; i++) {
    const char *v = vals.items[i];
    if (is_assignment(v) || str_in(v, leads)) {
      led = true;
      if (strncmp(v, "CARGO_TARGET_DIR=", 17) == 0) b->private_target = true;
    } else if (led && str_in(v, lead_values)) {
      i++;
    } else if (!led || !match_exact_re(v, "^(-.*|[0-9.]+[smhd]?)$")) {
      break;
    }
  }
  size_t first = i;
  if (i + 1 < vals.len) {
    const char *launcher = base_name(vals.items[i]);
    const char *verb = vals.items[i + 1];
    by_rustup = strcmp(launcher, "rustup") == 0 && strcmp(verb, "run") == 0;
    bool runs_rest = by_rustup || (strcmp(launcher, "direnv") == 0 && strcmp(verb, "exec") == 0);
    launched = runs_rest || strcmp(launcher, "mise") == 0 || strcmp(launcher, "nix") == 0;
    if (launched) {
      for (size_t j = i + 1; j < vals.len; j++) {
        const char *before = vals.items[j - 1];
        if (strcmp(base_name(vals.items[j]), tool) != 0) continue;
        if (!runs_rest && strcmp(before, "--") != 0 && strcmp(before, "-c") != 0 && strcmp(before, "--command") != 0) continue;
        i = j;
        break;
      }
    }
  }
  if (i >= vals.len || strcmp(base_name(vals.items[i]), tool) != 0) goto done;
  size_t sub = i + 1;
  if (sub < vals.len && vals.items[sub][0] == '+') sub++;
  size_t after_toolchain = sub;
  while (sub < vals.len && vals.items[sub][0] == '-') sub += str_in(vals.items[sub], cargo_values) ? 2 : 1;
  if (sub >= vals.len || !span_in(vals.items[sub], strcspn(vals.items[sub], ")`"), builds)) goto done;
  found = true;
  for (size_t k = sub + 1; k < vals.len && strcmp(vals.items[k], "--") != 0; k++) {
    if (strncmp(vals.items[k], "--target-dir", 12) == 0) b->private_target = true;
  }
  bool plain = strcmp(raws.items[i], tool) == 0;
  if (!plain) b->dir = cargo_dir(raws.items[i], vals.items[i]);
  if (after_toolchain > i + 1) b->toolchain = xstrdup(raws.items[i + 1] + 1);
  else if (by_rustup && i == first + 3) b->toolchain = xstrdup(raws.items[first + 2]);
  b->swaps = (plain || b->dir) && sub == after_toolchain && (!by_rustup || i == first + 3);
  b->shim_takes = plain && !launched;
  b->start = token_offset(seg, &raws, by_rustup ? first : i);
  b->end = token_offset(seg, &raws, after_toolchain - 1) + strlen(raws.items[after_toolchain - 1]);
done:
  strlist_free(&raws);
  strlist_free(&vals);
  return found;
}

static char *rewrite_cargo_at(const char *cmd, size_t start, size_t *end) {
  RustBuild b;
  char *swapped = NULL;
  if (find_rust_build(cmd + start, *end - start, "cargo", &b) && b.swaps) {
    Buf out;
    buf_init(&out);
    buf_put_n(&out, cmd + start, b.start);
    size_t dir_len = b.dir ? strlen(b.dir) : 0;
    bool is_shim = dir_len >= strlen(MBX_SHIM_DIR) && strcmp(b.dir + dir_len - strlen(MBX_SHIM_DIR), MBX_SHIM_DIR) == 0;
    if ((b.dir && !is_shim) || b.toolchain)
      buf_printf(&out, "env PATH=\"%s:$PATH\" ", b.dir && !is_shim ? b.dir : "$HOME/.cargo/bin");
    buf_put(&out, "mbx");
    if (b.toolchain) buf_printf(&out, " +%s", b.toolchain);
    *end = start + b.end;
    swapped = buf_take(&out);
  }
  rust_build_free(&b);
  return swapped;
}

static char *note_private_target_at(const char *cmd, size_t start, size_t *end) {
  RustBuild b;
  if (find_rust_build(cmd + start, *end - start, "mbx", &b) && b.private_target) {
    strlist_push_unique(&outline_notes,
                        "Next time leave out --target-dir and CARGO_TARGET_DIR: mbx keeps a warm target per checkout at "
                        "./target, and a private one starts cold.");
  }
  rust_build_free(&b);
  return NULL;
}

static bool mbx_shim_ready(void) {
  const char *home = getenv("HOME");
  if (!home) return false;
  Buf path;
  buf_init(&path);
  buf_printf(&path, "%s" MBX_SHIM_DIR "/cargo", home);
  bool ready = access(path.data, X_OK) == 0;
  buf_free(&path);
  return ready;
}

static bool misses_mbx(const char *seg, bool shimmed) {
  if (strstr(seg, "cargo") == NULL) return false;
  size_t len = strlen(seg);
  while (len > 0 && strchr(")\"` \t", seg[len - 1]) != NULL) len--;
  RustBuild b;
  bool misses = find_rust_build(seg, len, "cargo", &b);
  if (misses && b.shim_takes) {
    if (!shimmed && shim_lands) needs_shim = true;
    misses = !shimmed && !shim_lands;
  }
  rust_build_free(&b);
  return misses;
}

static char *rename_cmd_word(char *cmd, const char *word, const char *repl, bool (*takes)(const char *, size_t),
                             const char *label, StrList *rewrites) {
  size_t off = 0;
  size_t at;
  while (find_cmd_word(cmd, off, word, &at)) {
    size_t end = at + strlen(word);
    if (offset_in_quotes(cmd, at) || (takes && !takes(cmd, at))) {
      off = end;
      continue;
    }
    char *next = replace_span(cmd, (regoff_t)at, (regoff_t)end, repl);
    off = at + strlen(repl);
    free(cmd);
    cmd = next;
    strlist_push_unique(rewrites, label);
  }
  return cmd;
}

static bool splits_words(char c) {
  return isspace((unsigned char)c) || strchr(";&|()", c) != NULL;
}

static void put_changed_part(Buf *out, const char *before, const char *after) {
  size_t blen = strlen(before), alen = strlen(after);
  size_t least = blen < alen ? blen : alen;
  size_t head = 0, tail = 0;
  while (head < least && before[head] == after[head]) head++;
  while (head > 0 && !splits_words(before[head - 1])) head--;
  while (tail < least - head && before[blen - tail - 1] == after[alen - tail - 1]) tail++;
  while (tail > 0 && !splits_words(before[blen - tail])) tail--;
  buf_put(out, "'");
  buf_put_n(out, after + head, alen - tail - head);
  buf_put(out, "' in place of '");
  buf_put_n(out, before + head, blen - tail - head);
  buf_put(out, "'");
}

static void put_rewrite_message(Buf *out, const StrList *rewrites, const char *before, const char *after) {
  buf_put(out, "shell-guard ran ");
  if (rewrites->len == 0) put_changed_part(out, before, after);
  for (size_t i = 0; i < rewrites->len; i++) {
    char *label = xstrdup_n(rewrites->items[i], strcspn(rewrites->items[i], ";"));
    if (i) buf_put(out, ", ");
    for (char *swap = label, *next; swap; swap = next) {
      next = strstr(swap, ", ");
      if (next) {
        *next = '\0';
        next += 2;
      }
      char *arrow = strstr(swap, " -> ");
      if (arrow) {
        *arrow = '\0';
        buf_printf(out, "%s instead of ", arrow + 4);
      }
      buf_printf(out, "%s%s", swap, next ? ", " : "");
    }
    free(label);
  }
}

static int run_shell_guard_core(const JVal *root, const char *orig_cmd, bool enforce_cosmetic, bool codex_mode, Buf *deny_out, char **rewritten_cmd, Buf *rewrite_json) {
  if (!orig_cmd || !orig_cmd[0]) return 0;
  char *cmd = xstrdup(orig_cmd);
  StrList rewrites;
  strlist_init(&rewrites);

  const char *hook_evt = root ? jobj_str(root, "hook_event_name") : NULL;
  const char *sh_base = shell_basename();
  bool nested = nested_dir != NULL;
  bool is_zsh = !nested && strcmp(sh_base, "zsh") == 0;
  bool tool_off = env_nonempty("TOOL_GUARD_OFF");
  bool pre_tool_use = hook_evt && strcmp(hook_evt, "PreToolUse") == 0;
  char *base_dir = get_cwd_fallback(root);
  if (!nested) {
    strlist_init(&outline_notes);
    nudge_on = pre_tool_use && rewrite_json && !enforce_cosmetic;
    needs_shim = false;
    shim_lands = pre_tool_use && !tool_off && (rewrite_json || rewritten_cmd) && strstr(cmd, "cargo") != NULL && mbx_shim_ready();
  }

  if (strstr(cmd, "sh ") != NULL) {
    bool has_heredoc = strstr(cmd, "<<") != NULL;
    wrap_scan = (WrapScan){ root, base_dir, enforce_cosmetic, codex_mode, pre_tool_use && !tool_off && !has_heredoc,
                            &rewrites, deny_out, 0 };
    char *scanned = rewrite_segments(has_heredoc ? strip_heredocs(cmd) : xstrdup(cmd), rewrite_wrapped_at,
                                     "inside sh -c", &rewrites);
    if (wrap_scan.rc != 0) {
      free(scanned);
      free(cmd);
      free(base_dir);
      strlist_free(&rewrites);
      if (!nested) strlist_free(&outline_notes);
      return wrap_scan.rc;
    }
    if (has_heredoc) {
      free(scanned);
    } else {
      free(cmd);
      cmd = scanned;
    }
  }
  bool prints = strstr(cmd, "echo") != NULL || strstr(cmd, "printf") != NULL;
  if (strstr(cmd, "<<") != NULL || (prints && (strstr(cmd, "sh") || strstr(cmd, "eval") || strstr(cmd, "/dev/")))) {
    WrapScan outer = { root, base_dir, enforce_cosmetic, codex_mode, false, &rewrites, deny_out, 0 };
    int fed_rc = guard_fed_code(&outer, cmd);
    if (fed_rc != 0) {
      free(cmd);
      free(base_dir);
      strlist_free(&rewrites);
      if (!nested) strlist_free(&outline_notes);
      return fed_rc;
    }
  }
  if (pre_tool_use && !tool_off && !codex_mode && rewrite_json && strstr(cmd, "grep") != NULL && strstr(cmd, "<<") == NULL) {
    wrap_scan.dir = base_dir;
    cmd = rewrite_segments(cmd, note_outline_at, "", &rewrites);
  }

  if (pre_tool_use && !tool_off && strstr(cmd, "<<") == NULL) {
    regmatch_t m[8];
    size_t at;
    if (!enforce_cosmetic && !nested) {
      cd_rewrite_in_scratch = relative_writes_in_scratch(cmd);
      cmd = rewrite_segments(cmd, rewrite_cd_at, "cd DIR -> z DIR", &rewrites);
      cd_rewrite_in_scratch = false;
    }

    if (!enforce_cosmetic && has_pair(cmd, "sed", "-n")) {
      regex_t sed_re;
      regcomp(&sed_re, "(^|[[:space:]|;&(])sed[[:space:]]+-n[[:space:]]+['\"]?([0-9]+)(,([0-9]+))?p['\"]?([[:space:]]|$)", REG_EXTENDED);
      while (regexec(&sed_re, cmd, 6, m, 0) == 0) {
        Buf r;
        buf_init(&r);
        buf_put_n(&r, cmd + m[1].rm_so, (size_t)(m[1].rm_eo - m[1].rm_so));
        buf_put(&r, "bat -pp -r ");
        buf_put_n(&r, cmd + m[2].rm_so, (size_t)(m[2].rm_eo - m[2].rm_so));
        buf_putc(&r, ':');
        if (m[4].rm_so >= 0) {
          buf_put_n(&r, cmd + m[4].rm_so, (size_t)(m[4].rm_eo - m[4].rm_so));
        } else {
          buf_put_n(&r, cmd + m[2].rm_so, (size_t)(m[2].rm_eo - m[2].rm_so));
        }
        buf_put_n(&r, cmd + m[5].rm_so, (size_t)(m[5].rm_eo - m[5].rm_so));
        char *next = replace_span(cmd, m[0].rm_so, m[0].rm_eo, r.data);
        buf_free(&r);
        free(cmd);
        cmd = next;
        strlist_push_unique(&rewrites, "sed -n 'A,Bp' -> bat -pp -r A:B");
      }
      regfree(&sed_re);
    }

    if (!enforce_cosmetic) {
      bool in_repl = rewrite_json && is_code_mode_call(root);
      grep_keeps_no_match = rewrite_json && !codex_mode && !nested;
      cmd = rewrite_segments(cmd, rewrite_grep_at,
                             in_repl ? "grep -r -> bgrep; in REPL scripts search the checkout with "
                                       "tools.mcp__fff__multi_grep({patterns, constraints}) or trace a symbol with "
                                       "'codedb REPO explain SYM --local'"
                                     : "grep -r -> bgrep",
                             &rewrites);
      grep_keeps_no_match = false;
      if (rewrite_json) {
        char *cat_dir = get_cwd_fallback(root);
        cat_rewrite_dir = cat_dir;
        cat_rewrite_long = in_repl;
        cmd = rewrite_segments(cmd, rewrite_cat_at, !in_repl ? "cat FILE -> bat -pp FILE" : "cat FILE -> bat -pp FILE; in REPL scripts read with file(PATH).slice(A, N), locate with tools.mcp__fff__grep({query, path}) or 'codedb REPO outline FILE'", &rewrites);
        cat_rewrite_dir = NULL;
        free(cat_dir);
      }
      if (rewrite_json && strstr(cmd, "AX_FAILED=1 curl") == NULL) {
        cmd = rewrite_segments(cmd, rewrite_fetch_at, "curl -> ax, | sh -> | bashka", &rewrites);
      }

      cmd = rename_cmd_word(cmd, "rg", "bgrep", NULL, "rg -> bgrep", &rewrites);
      cmd = rewrite_segments(cmd, rewrite_bgrep_flags_at,
                             "grep flags on bgrep -> bgrep flags; bgrep searches folders and reads extended regex by "
                             "default, -r means --replace, -E means --encoding, and -g GLOB filters files",
                             &rewrites);
      cmd = rewrite_segments(cmd, rewrite_du_at, "du -s -> bdu -s", &rewrites);
      cmd = rewrite_segments(cmd, rewrite_ls_at,
                             "ls -> blsd; next time use blsd directly (keep eza for -D/-f/-@/-O/--git-repos/--short-nix)",
                             &rewrites);
      cmd = rewrite_segments(cmd, rewrite_eza_at,
                             "eza -> blsd; next time use blsd directly (keep eza for -D/-f/-@/-O/--git-repos/--short-nix)",
                             &rewrites);
      cmd = rename_cmd_word(cmd, "lsd", "blsd", blsd_takes_lsd, "lsd -> blsd", &rewrites);
      cmd = rewrite_segments(cmd, rewrite_find_at, "find -> bfd", &rewrites);

      cmd = rename_cmd_word(cmd, "fd", "bfd", bfd_takes, "fd -> bfd", &rewrites);
    }

    if (swaps_land && (rewrite_json || rewritten_cmd) && strstr(cmd, "cargo") != NULL) {
      cmd = rewrite_segments(cmd, rewrite_cargo_at, "cargo -> mbx", &rewrites);
    }
    if (nudge_on && strstr(cmd, "mbx") != NULL) cmd = rewrite_segments(cmd, note_private_target_at, "", &rewrites);

    char *guard_cwd = get_cwd_fallback(root);
    size_t off = 0;
    while (find_cmd_word(cmd, off, "git", &at) && cmd[at + 3]) {
      size_t so = at;
      size_t eo = at + 4 + strcspn(cmd + at + 4, ";&|<>()");
      if (cmd[eo] == '>' || cmd[eo] == '<') {
        while (eo > so && isdigit((unsigned char)cmd[eo - 1])) eo--;
      }
      while (eo > so && isspace((unsigned char)cmd[eo - 1])) eo--;
      char *seg = xstrdup_n(cmd + so, eo - so);
      Buf why;
      buf_init(&why);
      char *rep = jj_route_git(seg, guard_cwd, so == 0, &why);
      free(seg);
      if (rep) {
        char *next = replace_span(cmd, (regoff_t)so, (regoff_t)eo, rep);
        off = so + strlen(rep);
        free(cmd);
        cmd = next;
        strlist_push_unique(&rewrites, why.data);
        free(rep);
      } else {
        off = eo;
      }
      buf_free(&why);
    }
    free(guard_cwd);

    if (!enforce_cosmetic && (find_cmd_word(cmd, 0, "cp", &at) || find_cmd_word(cmd, 0, "fcp", &at)) &&
        strstr(cmd, "/nix/store") == NULL) {
      regex_t cp_re;
      regcomp(&cp_re,
              "(^|[;&|][[:space:]]*)(cp([[:space:]]+-[rRpac]+)*|fcp([[:space:]]+-[rRpacf]+)+)[[:space:]]+([^-[:space:]])",
              REG_EXTENDED);
      size_t cp_off = 0;
      while (cp_off < strlen(cmd) && regexec(&cp_re, cmd + cp_off, 6, m, cp_off ? REG_NOTBOL : 0) == 0) {
        size_t so = cp_off + (size_t)m[2].rm_so;
        size_t eo = cp_off + (size_t)m[5].rm_so;
        if (offset_in_quotes(cmd, so)) {
          cp_off = eo;
          continue;
        }
        bool was_fcp = cmd[so] == 'f';
        char *next = replace_span(cmd, (regoff_t)so, (regoff_t)eo, "fcp ");
        cp_off = so + strlen("fcp ");
        free(cmd);
        cmd = next;
        strlist_push_unique(&rewrites, was_fcp ? "fcp -R -> fcp (it takes no flags)" : "cp [-rRpac] -> fcp");
      }
      regfree(&cp_re);
    }

    if (is_zsh && strstr(cmd, "PIPESTATUS") != NULL) {
      regex_t ps_re;
      regcomp(&ps_re, "\\$\\{PIPESTATUS\\[([0-9]+)\\]\\}", REG_EXTENDED);
      while (regexec(&ps_re, cmd, 2, m, 0) == 0) {
        char *idx_s = xstrdup_n(cmd + m[1].rm_so, (size_t)(m[1].rm_eo - m[1].rm_so));
        long idx = strtol(idx_s, NULL, 10) + 1;
        free(idx_s);
        Buf r;
        buf_init(&r);
        buf_printf(&r, "${pipestatus[%ld]}", idx);
        char *next = replace_span(cmd, m[0].rm_so, m[0].rm_eo, r.data);
        buf_free(&r);
        free(cmd);
        cmd = next;
        strlist_push_unique(&rewrites, "${PIPESTATUS[N]} -> ${pipestatus[N+1]}");
      }
      regfree(&ps_re);

      if (strstr(cmd, "${PIPESTATUS[@]}") != NULL) {
        char *next = str_replace_all(cmd, "${PIPESTATUS[@]}", "${pipestatus[@]}");
        free(cmd);
        cmd = next;
        strlist_push_unique(&rewrites, "PIPESTATUS -> pipestatus");
      }
    }
  }

  char *cmd_no_hd = strip_heredocs(cmd);
  StrList segs, segs_blank;
  strlist_init(&segs);
  strlist_init(&segs_blank);
  extract_segments(cmd_no_hd, false, &segs);
  extract_segments(cmd_no_hd, true, &segs_blank);

  char *dir_stack[32];
  size_t dir_depth = 0;
  bool code_mode = is_code_mode_call(root);
  int rc = 0;

  if (!env_nonempty("EDIT_GUARD_OFF")) {
    bool only_scratch_heredoc = false;
    if (strstr(cmd, "<<") != NULL && !has_inline_flag(cmd_no_hd)) {
      bool all_hd_are_cat_tee = true;
      bool saw_hd_seg = false;
      for (size_t i = 0; i < segs_blank.len; i++) {
        if (strstr(segs_blank.items[i], "<<") == NULL) continue;
        saw_hd_seg = true;
        if (!is_cat_or_tee(segs_blank.items[i])) {
          all_hd_are_cat_tee = false;
          break;
        }
      }
      if (saw_hd_seg && all_hd_are_cat_tee) {
        StrList stgts;
        strlist_init(&stgts);
        collect_write_targets(&segs, opens_heredoc, &stgts);
        only_scratch_heredoc = writes_only_scratch(&stgts, cmd);
        strlist_free(&stgts);
      }
    }
    if (!only_scratch_heredoc && (strstr(cmd, "<<") != NULL || has_inline_flag(cmd)) &&
        (strstr(cmd, "open(") != NULL || strstr(cmd, "write") != NULL) &&
        re_match_line(cmd, "open\\([^)]*,[[:space:]]*(mode[[:space:]]*=[[:space:]]*)?['\"][wax]|write_text\\(|writelines\\(|\\.write\\(|writeFile", 0)) {
      buf_put(deny_out,
              code_mode
                  ? "Inline script file writes denied. In REPL scripts use edit(PATH, [[old, next]]) or write(PATH, text)."
                  : "Inline script file writes denied. Use Edit or Write.");
      rc = 2;
      goto done;
    }
    const JVal *poll_ti = root ? jobj_get(root, "tool_input") : NULL;
    const JVal *poll_bg = poll_ti ? jobj_get(poll_ti, "run_in_background") : NULL;
    bool in_background = poll_bg && poll_bg->type == J_BOOL && poll_bg->u.b;
    if (!in_background && strstr(cmd_no_hd, "sleep") != NULL &&
        (strstr(cmd_no_hd, "until") != NULL || strstr(cmd_no_hd, "while") != NULL) &&
        re_match_line(cmd_no_hd,
                      "(^|[;&|(`[:space:]])(until|while)[[:space:]].*;[[:space:]]*do[[:space:]]"
                      "(.*[;&|(`[:space:]])?(/bin/)?sleep[[:space:]]+[0-9]",
                      0)) {
      buf_printf(deny_out, "Foreground sleep-poll denied. %s", wait_advice(code_mode));
      rc = 2;
      goto done;
    }
    int sleep_max = code_mode ? CODE_MODE_WAIT_MAX_SECONDS : SLEEP_MAX_SECONDS;
    int poll_max = code_mode ? CODE_MODE_WAIT_MAX_SECONDS : POLL_MAX_SECONDS;
    if (!in_background && (sleeps_too_long(cmd_no_hd, sleep_max) || polls_too_long(cmd_no_hd, poll_max))) {
      buf_printf(deny_out, "Waiting over %d seconds denied. %s", sleep_max, wait_advice(code_mode));
      rc = 2;
      goto done;
    }
    if (!in_background && any_seg(&segs, streams_convex_logs)) {
      buf_put(deny_out,
              "convex logs streams forever, and a tool timeout only moves it to the background. Prefix it with 'timeout 10' (exit 124 is normal), as in 'timeout 10 bunx convex logs --history 50'.");
      rc = 2;
      goto done;
    }
    if (runs_sed_in_place(cmd_no_hd)) {
      buf_put(deny_out,
              code_mode
                  ? "in-place sed denied. In REPL scripts use edit(PATH, [[old, next]])."
                  : "in-place sed denied. Use Edit.");
      rc = 2;
      goto done;
    }
    if (any_seg(&segs_blank, edits_in_place)) {
      buf_put(deny_out,
              code_mode
                  ? "in-place perl/ruby denied. In REPL scripts use edit(PATH, [[old, next]]) or 'sg -p PAT -r REPL --lang X DIR -U'."
                  : "in-place perl/ruby denied. Use Edit or 'sg -p PAT -r REPL --lang X DIR -U'.");
      rc = 2;
      goto done;
    }
    if (strstr(cmd, "<<") != NULL) {
      bool has_hd_write = false;
      for (size_t i = 0; i < segs_blank.len && !has_hd_write; i++) {
        if (!opens_heredoc(segs_blank.items[i])) continue;
        char *cleaned = drop_devnull(segs_blank.items[i]);
        has_hd_write = tee_operand(cleaned) || next_redirect(cleaned, "&>");
        free(cleaned);
      }

      if (has_hd_write) {
        StrList tgts;
        strlist_init(&tgts);
        collect_write_targets(&segs, opens_heredoc, &tgts);
        bool scratch_ok = writes_only_scratch(&tgts, cmd);
        strlist_free(&tgts);
        if (!scratch_ok) {
          buf_put(deny_out,
                  code_mode
                      ? "heredoc into a file denied outside the scratchpad. In REPL scripts use write(PATH, text) or edit(PATH, [[old, next]])."
                      : "heredoc into a file denied outside the scratchpad. Use Write or Edit.");
          rc = 2;
          goto done;
        }
      }
    }
    if (any_seg(&segs_blank, echoes_to_file)) {
      StrList tgts;
      strlist_init(&tgts);
      collect_write_targets(&segs, runs_echo, &tgts);
      bool scratch_ok = writes_only_scratch(&tgts, cmd);
      strlist_free(&tgts);
      if (!scratch_ok) {
        buf_put(deny_out,
                code_mode
                    ? "echo/printf into a file denied outside the scratchpad. In REPL scripts use edit(PATH, [[old, next]]) or write(PATH, text)."
                    : "echo/printf into a file denied outside the scratchpad. Use Edit or Write.");
        rc = 2;
        goto done;
      }
    }
  }

  if (!tool_off && (any_seg(&segs_blank, burns_cpu) || has_empty_loop(&segs_blank))) {
    buf_put(deny_out,
            "CPU burner denied. Reproduce a timing bug by injecting the delay (proxy or fake clock). "
            "If only real load will do, ask the user to run it.");
    rc = 2;
    goto done;
  }
  bool shimmed = names_escape(cmd, MBX_SHIM_PATH);
  for (size_t i = 0; !tool_off && i < segs.len; i++) {
    if (!misses_mbx(segs.items[i], shimmed)) continue;
    buf_put(deny_out,
            "This cargo build has no automatic mbx form. Type 'mbx build ...' or 'mbx test ...' with the same arguments, flags after "
            "the subcommand. For another toolchain: 'env PATH=\"$HOME/.cargo/bin:$PATH\" mbx +TOOLCHAIN build ...'. "
            "If mbx itself fails, run 'mbx doctor' and report what it says.");
    rc = 2;
    goto done;
  }
  if (!tool_off && runs_remote_script(cmd_no_hd)) {
    buf_put(deny_out,
            "Remote installers run through bashka. Audit: 'ax --body URL | bashka --check'. "
            "After reading the findings, install: 'ax --body URL | bashka --name PKG --yes [-- ARGS]'.");
    rc = 2;
    goto done;
  }

  char *work_dir = get_cwd_fallback(root);
  if (denies_recursive_rm(&segs, cmd_no_hd, work_dir, deny_out) || denies_typed_rm(work_dir, deny_out)) {
    free(work_dir);
    rc = 2;
    goto done;
  }
  bool uv_off = env_nonempty("UV_GUARD_OFF");
  bool jj_off = env_nonempty("JJ_GUARD_OFF");
  const char *home = getenv("HOME");
  static const char *const git_writes[] = { "add", "commit", "checkout", "switch", "stash", "reset", "restore", "rebase",
                                            "merge", "cherry-pick", "revert", "pull", "am", "rm", "mv", NULL };
  const char *jj_pr_route =
      "jj workspace: use 'jj pr NAME -m MSG -F BODY' (--land [--wait]). Stack: 'gh stack link A B C'.";

  for (size_t i = 0; i < segs.len; i++) {
    const char *seg = segs.items[i];
    if (strcmp(seg, "(") == 0) {
      if (dir_depth < 32) dir_stack[dir_depth++] = xstrdup(work_dir);
      continue;
    }
    if (strcmp(seg, ")") == 0) {
      if (dir_depth > 0) {
        free(work_dir);
        work_dir = dir_stack[--dir_depth];
      }
      continue;
    }
    size_t fw_len = strcspn(seg, " \t\n\r");
    char *fw = xstrdup_n(seg, fw_len);

    if (!uv_off && is_python_or_env_mgr(fw) &&
        !(strstr(fw, "python") != NULL && !re_match_line(seg, "[[:space:]]-m[[:space:]]*(pip|venv|ensurepip|virtualenv)", 0) &&
          nudge("run Python with 'uv run script.py', 'uv run python -c ...', or 'uv run - <<PY'."))) {
      buf_put(deny_out,
              "Bare Python denied. Use 'uv run script.py', 'uv run python -c ...', 'uv run - <<PY', or 'uv add PKG'.");
      free(fw);
      free(work_dir);
      rc = 2;
      goto done;
    }

    if (!tool_off) {
      if (strcmp(fw, "awk") == 0 && match_exact_re(seg, "^awk[[:space:]]-i.*")) {
        buf_put(deny_out,
                code_mode
                    ? "in-place awk denied. In REPL scripts use edit(PATH, [[old, next]])."
                    : "in-place awk denied. Use Edit.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (strstr(seg, "bgrep") != NULL) {
        bool ambiguous = false;
        char *fixed_flags = fix_bgrep_flags(seg, strlen(seg), &ambiguous);
        if (ambiguous) {
          buf_put(deny_out,
                  "bgrep -r denied: it means --replace and rewrites the matches it prints. Folders are searched by "
                  "default, so use 'bgrep -n PAT DIR', or '--replace TEXT' to replace.");
        } else if (fixed_flags) {
          buf_printf(deny_out, "grep flags on bgrep denied. Use: %s", fixed_flags);
        }
        bool grep_flags = ambiguous || fixed_flags != NULL;
        free(fixed_flags);
        if (grep_flags) {
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
      }
      if (invokes_wrangler(seg) && !names_escape(cmd, "CF_FAILED=1")) {
        buf_put(deny_out,
                "wrangler denied. Use the cf CLI: run 'cf cli search \"TASK\"', then the command it returns "
                "(deployment history: 'cf workers deployments list --worker NAME'). If cf cannot do it, use "
                "'CF_FAILED=1 bunx wrangler ...' and say why.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (runs_node_script(seg) && !names_escape(cmd, "BUN_FAILED=1") &&
          !nudge("run JS with 'bun FILE', 'bun -e CODE', 'bun - <<JS', or 'bun test' for node --test.")) {
        buf_put(deny_out,
                "node denied. Use 'bun FILE', 'bun -e CODE', 'bun - <<JS', or 'bun test' for node --test. "
                "If bun fails or a tool needs real Node: 'BUN_FAILED=1 node ...' and say why.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (!enforce_cosmetic && invokes_curl(seg) && strstr(cmd, "AX_FAILED=1 curl") == NULL) {
        char *as_ax = curl_seg_to_ax(seg, strlen(seg));
        bool rewritable = as_ax && !hook_evt;
        if (!rewritable && nudge_on) {
          Buf tip;
          buf_init(&tip);
          if (as_ax) buf_printf(&tip, "type: %s", as_ax);
          else
            buf_put(&tip,
                    "fetch with 'ax URL' (status, ms, headers and body as JSON; it follows redirects, so "
                    "'| bjq .status' is the final status) or 'ax --body URL'. Keep curl for what ax cannot do.");
          rewritable = nudge(tip.data);
          buf_free(&tip);
        }
        if (!rewritable && as_ax) buf_printf(deny_out, "curl denied here. Use: %s", as_ax);
        else if (!rewritable)
          buf_put(deny_out,
                  "curl denied; this form has no automatic ax rewrite. 'ax URL' reports status, "
                  "ms, headers and body as JSON (status: '| bjq .status'); 'ax --body URL' prints the body. It takes "
                  "-X/-H/-d/-u/-I/-o/-k/-m/-f. If ax fails, use 'AX_FAILED=1 curl ...' and explain why.");
        free(as_ax);
        if (!rewritable) {
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
      }
      if (enforce_cosmetic) {
        if ((strcmp(fw, "sed") == 0) && !sed_reads_stdin(seg)) {
          buf_put(deny_out,
                  "sed on a file denied. Use 'bat -pp -r A:B FILE' to read, Edit to change, or 'CMD | sed'.");
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strcmp(fw, "sd") == 0) {
          buf_put(deny_out,
                  "sd is not installed. Use Edit or 'CMD | sed s/A/B/'.");
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strcmp(fw, "find") == 0) {
          buf_put(deny_out,
                  "find denied. Use 'bfd PATTERN DIR' (hidden and ignored: -H -I; A or B: 'A|B'; size: -S +8M).");
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strstr(fw, "rg") != NULL && re_match_line(fw, "(^['\"]?|/)rg['\"]?$", 0)) {
          buf_put(deny_out,
                  "rg denied. Use 'bgrep -n PAT DIR', 'CMD | bgrep PAT', or mcp_fff_multi_grep for several identifiers.");
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strcmp(fw, "grep") == 0 || strcmp(fw, "egrep") == 0 || strcmp(fw, "fgrep") == 0) {
          bool rec = false;
          char *as_bgrep = grep_seg_to_bgrep(seg, strlen(seg), &rec);
          if (rec) {
            if (as_bgrep) buf_printf(deny_out, "recursive grep denied. Use: %s", as_bgrep);
            else
              buf_put(deny_out,
                      "recursive grep denied. Use 'bgrep PAT DIR' (-g GLOB for --include).");
            free(as_bgrep);
            free(fw);
            free(work_dir);
            rc = 2;
            goto done;
          }
          free(as_bgrep);
        }
        if (strcmp(fw, "cd") == 0) {
          size_t active_segs = 0;
          for (size_t k = 0; k < segs.len; k++) {
            if (segs.items[k][0] != '\0' && strcmp(segs.items[k], "(") != 0 && strcmp(segs.items[k], ")") != 0) {
              active_segs++;
            }
          }
          if (active_segs <= 1) {
            buf_put(deny_out,
                    "cd denied. Use 'z DIR && CMD'.");
            free(fw);
            free(work_dir);
            rc = 2;
            goto done;
          }
        }

        if (strcmp(fw, "cp") == 0) {
          buf_put(deny_out,
                  "cp denied. Use 'fcp SRC DST' (no flags). From /nix/store: 'tar -C SRC -cf - . | tar -C DST -xf - && chmod -R u+w DST'.");
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strcmp(fw, "curl") == 0 && strstr(cmd, "AX_FAILED=1 curl") == NULL) {
          buf_put(deny_out,
                  "curl denied. Use 'ax URL' (-X/-H/-d/-u/-I/-o/-k/-m/-f, --body). If ax fails: 'AX_FAILED=1 curl ...' and say why.");
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strcmp(fw, "cat") == 0 || strcmp(fw, "bat") == 0) {
          char *lf = NULL;
          long ll = 0;
          if (read_too_long(seg, cmd_no_hd, work_dir, &lf, &ll)) {
            buf_printf(deny_out,
                       "%s has %ld lines. Use 'bgrep -n PAT FILE', then 'bat -pp -r A:B FILE' or Read offset/limit.",
                       lf, ll);
            free(lf);
            free(fw);
            free(work_dir);
            rc = 2;
            goto done;
          }
        }

        const char *js = seg;
        if (strncmp(js, "bunx", 4) == 0 && isspace((unsigned char)js[4])) {
          js += 4;
        } else if ((strncmp(js, "npx", 3) == 0 || strncmp(js, "pnpx", 4) == 0)) {
          size_t pfx = (js[0] == 'n') ? 3 : 4;
          if (isspace((unsigned char)js[pfx])) js += pfx;
        } else if (strncmp(js, "bun x ", 6) == 0) {
          js += 6;
        } else if (strncmp(js, "pnpm exec ", 10) == 0 || strncmp(js, "pnpm dlx ", 9) == 0 ||
                   strncmp(js, "yarn dlx ", 9) == 0) {
          js += strcspn(js, " ");
          while (*js == ' ') js++;
          js += strcspn(js, " ");
        }
        while (*js && isspace((unsigned char)*js)) js++;
        if (strncmp(js, "--bun ", 6) == 0) js += 6;
        size_t jfw_len = strcspn(js, " \t\n\r");
        char *jfw = xstrdup_n(js, jfw_len);
        const char *js_tool = base_name(jfw);
        if (strcmp(js_tool, "tsc") == 0 || strcmp(js_tool, "vue-tsc") == 0) {
          buf_put(deny_out,
                  "tsc denied. Use 'bun check FILE', 'bun check -p DIR', 'bun check -b', or 'bun run typecheck'.");
          free(jfw);
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strcmp(js_tool, "eslint") == 0 || strcmp(js_tool, "oxlint") == 0) {
          buf_put(deny_out,
                  "eslint/oxlint denied. Use 'bun lint --type-aware [--fix]' or 'bun run lint'.");
          free(jfw);
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strcmp(js_tool, "prettier") == 0 || strcmp(js_tool, "oxfmt") == 0) {
          buf_put(deny_out,
                  "prettier/oxfmt denied. Use 'bun fmt [--check]' or 'bun run format[:check]'.");
          free(jfw);
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
        free(jfw);
      }

      if (strcmp(fw, "cat") == 0) {
        char *tgt = plain_cat_target(seg, cmd_no_hd, work_dir);
        if (tgt) {
          if (is_code_mode_call(root)) {
            buf_put(deny_out, "cat on a file denied. In a REPL script read with file(PATH).slice(A, N) or file(PATH).text(), locate with tools.mcp__fff__grep({query, path}) or 'codedb REPO outline FILE', or pipe 'cat FILE | CMD'.");
          } else if (codex_mode) {
            buf_put(deny_out, "cat on a file denied. Use 'bat -pp FILE' (span: -r A:B) or 'cat FILE | CMD'.");
          } else {
            buf_put(deny_out, "cat on a file denied. Use Read, 'bat -pp -r A:B FILE', or 'cat FILE | CMD'.");
          }
          free(tgt);
          free(fw);
          free(work_dir);
          rc = 2;
          goto done;
        }
      }
      if (strcmp(fw, "du") == 0 && !nudge("use 'bdu -d 1 DIR', or 'bdu -sh PATH' for totals.")) {
        buf_put(deny_out,
                "du denied. Use 'bdu -d 1 DIR', or 'bdu -sh PATH' for totals.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (strcmp(fw, "tree") == 0) {
        (void)nudge("list trees with 'blsd --tree --depth 2 --gitignore DIR'.");
      } else if (strcmp(fw, "eza") == 0 && !is_eza_only_seg(seg)) {
        (void)nudge("list with 'blsd -la DIR' or 'blsd --tree --depth 2 --gitignore DIR' (keep eza for -D/-f/-@/-O/--git-repos/--short-nix).");
      }
    }

    free(fw);

    StrList qraws, qvals;
    strlist_init(&qraws);
    strlist_init(&qvals);
    if (split_tokens_q(seg, strlen(seg), &qraws, &qvals) && qvals.len > 0) {
      const char *qw0 = qvals.items[0];
      if (strcmp(qw0, "cd") == 0) {
        const char *arg = (qvals.len > 1) ? qvals.items[1] : (home ? home : "");
        char *nw = resolve_dir(work_dir, arg);
        free(work_dir);
        work_dir = nw;
      } else if (strcmp(qw0, "z") == 0) {
        if (qvals.len == 1) {
          free(work_dir);
          work_dir = xstrdup(home ? home : "");
        } else if (qvals.len == 2 && strcmp(qvals.items[1], "-") == 0) {
          free(work_dir);
          work_dir = xstrdup("");
        } else if (qvals.len == 2) {
          char *zd = resolve_dir(work_dir, qvals.items[1]);
          if (!zd[0]) {
            free(zd);
            zd = query_zoxide(work_dir, &qvals.items[1], 1);
          }
          free(work_dir);
          work_dir = zd;
        } else {
          char *zd = query_zoxide(work_dir, &qvals.items[1], qvals.len - 1);
          free(work_dir);
          work_dir = zd;
        }
      }
    }
    strlist_free(&qraws);
    strlist_free(&qvals);

    if (jj_off) continue;

    StrList words;
    strlist_init(&words);
    split_words_ws(seg, &words);
    if (words.len == 0) {
      strlist_free(&words);
      continue;
    }
    const char *w0 = words.items[0];
    if (strcmp(w0, "git") == 0) {
      char *git_dir = xstrdup(work_dir);
      size_t wi = 1;
      while (wi < words.len) {
        const char *opt = words.items[wi];
        if (strcmp(opt, "-C") == 0 && wi + 1 < words.len) {
          char *nd = resolve_dir(git_dir, words.items[wi + 1]);
          free(git_dir);
          git_dir = nd;
          wi += 2;
        } else if (strcmp(opt, "-c") == 0 || strcmp(opt, "--git-dir") == 0 ||
                   strcmp(opt, "--work-tree") == 0 || strcmp(opt, "--namespace") == 0) {
          wi += 2;
        } else if (opt[0] == '-') {
          wi += 1;
        } else {
          break;
        }
      }
      const char *sub = (wi < words.len) ? words.items[wi] : "";
      if (!tool_off) nudge_git_read(&words, wi, git_dir, strcmp(git_dir, work_dir) != 0, is_code_mode_call(root));
      if (str_in(sub, git_writes)) {
        if (in_jj_workspace(git_dir)) {
          buf_printf(deny_out,
                     "jj workspace: 'git %s' denied. Use jj (commit -m, new, edit, restore, rebase, git fetch); plain mv/rm for files.",
                     sub);
          free(git_dir);
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
      } else if (strcmp(sub, "init") == 0) {
        if (!git_words_name_scratch(&words) && !git_words_have(&words, wi + 1, "--bare")) {
          buf_put(deny_out,
                  "git init denied outside the scratchpad. Use 'jj git init --colocate'.");
          free(git_dir);
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
      } else if (strcmp(sub, "worktree") == 0) {
        const char *sub2 = (wi + 1 < words.len) ? words.items[wi + 1] : "";
        if (strcmp(sub2, "add") == 0 && in_jj_workspace(git_dir)) {
          buf_put(deny_out, "jj workspace: 'git worktree add' denied. Use 'jj workspace add --name NAME -r REV ../REPO.NAME'.");
          free(git_dir);
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
        if (strcmp(sub2, "add") == 0 && !git_words_name_scratch(&words)) {
          buf_put(deny_out,
                  "git worktree add denied. Use 'jj git init --colocate', then 'jj workspace add --name NAME ../REPO.NAME'. If asked for a Git worktree: 'wt switch --create BRANCH'.");
          free(git_dir);
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
      } else if (strcmp(sub, "push") == 0) {
        if (in_jj_workspace(git_dir)) {
          buf_put(deny_out, jj_pr_route);
          free(git_dir);
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
      }
      free(git_dir);
    } else if (strcmp(w0, "gh") == 0) {
      size_t wi = 1;
      while (wi < words.len) {
        const char *opt = words.items[wi];
        if (strcmp(opt, "-R") == 0 || strcmp(opt, "--repo") == 0) {
          wi += 2;
        } else if (opt[0] == '-') {
          wi += 1;
        } else {
          break;
        }
      }
      const char *sub1 = (wi < words.len) ? words.items[wi] : "";
      const char *sub2 = (wi + 1 < words.len) ? words.items[wi + 1] : "";
      Buf gh_cmd;
      buf_init(&gh_cmd);
      buf_printf(&gh_cmd, "%s %s", sub1, sub2);
      if (strcmp(gh_cmd.data, "pr create") == 0 || strcmp(gh_cmd.data, "pr merge") == 0 ||
          strcmp(gh_cmd.data, "stack init") == 0 || strcmp(gh_cmd.data, "stack add") == 0 ||
          strcmp(gh_cmd.data, "stack submit") == 0 || strcmp(gh_cmd.data, "stack rebase") == 0 ||
          strcmp(gh_cmd.data, "stack sync") == 0 || strcmp(gh_cmd.data, "stack push") == 0) {
        if (in_jj_workspace(work_dir)) {
          buf_put(deny_out, jj_pr_route);
          buf_free(&gh_cmd);
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
      } else if (strcmp(gh_cmd.data, "pr edit") == 0) {
        bool edits_meta = false;
        for (size_t k = 0; k < words.len; k++) {
          const char *w = words.items[k];
          if (strcmp(w, "--body") == 0 || strcmp(w, "--body-file") == 0 || strcmp(w, "-b") == 0 ||
              strcmp(w, "-F") == 0 || strcmp(w, "--title") == 0 || strcmp(w, "-t") == 0 ||
              strcmp(w, "--base") == 0 || strcmp(w, "-B") == 0) {
            edits_meta = true;
            break;
          }
        }
        if (edits_meta && in_jj_workspace(work_dir)) {
          buf_put(deny_out, jj_pr_route);
          buf_free(&gh_cmd);
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
      }
      buf_free(&gh_cmd);
    } else if (strcmp(w0, "jj") == 0) {
      size_t wi = 1;
      while (wi < words.len) {
        const char *opt = words.items[wi];
        if ((strcmp(opt, "-R") == 0 || strcmp(opt, "--repository") == 0 ||
             strcmp(opt, "--at-operation") == 0 || strcmp(opt, "--at-op") == 0 ||
             strcmp(opt, "--config") == 0 || strcmp(opt, "--config-file") == 0 ||
             strcmp(opt, "--color") == 0 || strcmp(opt, "--when") == 0) &&
            wi + 1 < words.len) {
          wi += 2;
        } else if (opt[0] == '-') {
          wi += 1;
        } else {
          break;
        }
      }
      const char *sub1 = (wi < words.len) ? words.items[wi] : "";
      const char *sub2 = (wi + 1 < words.len) ? words.items[wi + 1] : "";
      if (strcmp(sub1, "workspace") == 0 && strcmp(sub2, "add") == 0) {
        const char *dest = NULL;
        size_t k = wi + 2;
        while (k < words.len) {
          const char *arg = words.items[k];
          if ((strcmp(arg, "--name") == 0 || strcmp(arg, "-r") == 0 ||
               strcmp(arg, "--revision") == 0 || strcmp(arg, "--sparse-patterns") == 0) &&
              k + 1 < words.len) {
            k += 2;
          } else if (arg[0] == '-') {
            k += 1;
          } else {
            dest = arg;
            break;
          }
        }
        if (dest &&
            (strcmp(dest, "/tmp") == 0 || strncmp(dest, "/tmp/", 5) == 0 ||
             strcmp(dest, "/private/tmp") == 0 || strncmp(dest, "/private/tmp/", 13) == 0)) {
          buf_put(deny_out,
                  "jj workspace add under /tmp denied. Use 'jj new trunk()' for single-agent work, or 'agent-checkout create-many' / '../REPO.NAME' for parallel checkouts.");
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
      }
    }
    strlist_free(&words);
  }
  free(work_dir);

  if (!tool_off && is_zsh) {
    Buf no_sq;
    buf_init(&no_sq);
    const char *sp = cmd_no_hd;
    for (const char *quote; (quote = strchr(sp, '\'')) != NULL;) {
      const char *end = strchr(quote + 1, '\'');
      if (!end) break;
      buf_put_n(&no_sq, sp, (size_t)(quote - sp));
      sp = end + 1;
    }
    buf_put(&no_sq, sp);
    if (strstr(no_sq.data, "$PIPESTATUS") || strstr(no_sq.data, "${PIPESTATUS")) {
      buf_free(&no_sq);
      buf_put(deny_out,
              "PIPESTATUS denied in zsh. Use ${pipestatus[1]} (1-based).");
      rc = 2;
      goto done;
    }
    buf_free(&no_sq);
  }

  if (nested_rewrites) {
    for (size_t i = 0; i < rewrites.len; i++) strlist_push_unique(nested_rewrites, rewrites.items[i]);
  }
  if (!nested && needs_shim) {
    char *next = replace_span(cmd, 0, 0, "export " MBX_SHIM_PATH "; ");
    free(cmd);
    cmd = next;
    strlist_push_unique(&rewrites, "cargo -> mbx");
  }
  bool rewrote = strcmp(cmd, orig_cmd) != 0;
  if (rewrote && rewritten_cmd) *rewritten_cmd = xstrdup(cmd);
  if (!nested && (rewrote || outline_notes.len > 0)) {
    if (rewrite_json) {
      Buf why, ctx;
      buf_init(&why);
      buf_init(&ctx);
      for (size_t i = 0; i < rewrites.len; i++) {
        if (i) buf_put(&why, ", ");
        buf_put(&why, rewrites.items[i]);
      }
      if (rewrote) {
        buf_printf(&ctx, "shell-guard rewrote this command (%s) and ran ", why.data ? why.data : "");
        put_changed_part(&ctx, orig_cmd, cmd);
      }
      for (size_t i = 0; i < outline_notes.len; i++) {
        buf_printf(&ctx, "%s%s", ctx.len ? "\n" : "", outline_notes.items[i]);
      }
      buf_putc(rewrite_json, '{');
      if (rewrote && !codex_mode) {
        Buf shown;
        buf_init(&shown);
        put_rewrite_message(&shown, &rewrites, orig_cmd, cmd);
        buf_put(rewrite_json, "\"systemMessage\":");
        jwrite_str(rewrite_json, shown.data);
        buf_putc(rewrite_json, ',');
        buf_free(&shown);
      }
      buf_put(rewrite_json, "\"hookSpecificOutput\":{\"hookEventName\":\"PreToolUse\"");
      if (rewrote) {
        buf_put(rewrite_json, ",\"updatedInput\":");
        jwrite_obj_with_command(rewrite_json, root ? jobj_get(root, "tool_input") : NULL, cmd);
      }
      if (ctx.len) {
        buf_put(rewrite_json, ",\"additionalContext\":");
        jwrite_str(rewrite_json, ctx.data);
      }
      buf_put(rewrite_json, "}}\n");
      buf_free(&why);
      buf_free(&ctx);
    }
  }

done:
  free_dir_stack(dir_stack, dir_depth);
  free(cmd);
  free(cmd_no_hd);
  free(base_dir);
  strlist_free(&segs);
  strlist_free(&segs_blank);
  strlist_free(&rewrites);
  if (!nested) strlist_free(&outline_notes);
  return rc;
}

static int run_secret_read_guard_cmd(const char *cmd, const char *cwd, bool code_mode, Buf *deny_out) {
  if (env_nonempty("SECRET_READ_GUARD_OFF") || !cmd || !cmd[0]) return 0;
  static const char *const readers[] = {
    "cat", "bat", "head", "tail", "less", "more", "nl", "tac",
    "od", "xxd", "hexdump", "base64", "strings", NULL
  };
  static const char *const valued_flags[] = {
    "-n", "-c", "-r", "--line-range", "-l", "--language", "--theme",
    "--pager", "--paging", "--decorations", "--color", "--wrap",
    "--tabs", "-H", "--highlight-line", "--map-syntax", "-N", "-j", "-s", "-w", NULL
  };
  const char *home = getenv("HOME");
  const char *route = code_mode ? "file(PATH) or Read" : "Read";
  char *cmd_no_hd = strip_heredocs(cmd);
  StrList segs;
  strlist_init(&segs);
  extract_segments(cmd_no_hd, false, &segs);
  char *work_dir = xstrdup((cwd && cwd[0]) ? cwd : ".");
  char *dir_stack[32];
  size_t dir_depth = 0;
  int rc = 0;

  for (size_t i = 0; i < segs.len && rc == 0; i++) {
    const char *orig_seg = segs.items[i];
    if (strcmp(orig_seg, "(") == 0) {
      if (dir_depth < 32) dir_stack[dir_depth++] = xstrdup(work_dir);
      continue;
    }
    if (strcmp(orig_seg, ")") == 0) {
      if (dir_depth > 0) {
        free(work_dir);
        work_dir = dir_stack[--dir_depth];
      }
      continue;
    }
    size_t slen = strlen(orig_seg);
    while (slen > 0 && (orig_seg[slen - 1] == ')' || isspace((unsigned char)orig_seg[slen - 1]))) slen--;
    if (slen == 0) continue;

    StrList raws, vals;
    strlist_init(&raws);
    strlist_init(&vals);
    if (split_tokens_q(orig_seg, slen, &raws, &vals)) {
      size_t idx = skip_cmd_wrappers(&vals);
      step_cd_dir(&vals, idx, false, home, &work_dir);
      bool is_reader = (idx < vals.len && str_in(vals.items[idx], readers));
      for (size_t k = idx + 1; k < vals.len; k++) {
        const char *v = vals.items[k];
        const char *r = raws.items[k];
        if (strcmp(r, ">") == 0 || strcmp(r, ">>") == 0 || strcmp(r, "2>") == 0 || strcmp(r, "2>>") == 0) {
          k++;
          continue;
        }
        if (r[0] == '>' || strncmp(r, "2>", 2) == 0 || strncmp(r, "<<", 2) == 0) continue;
        if (strcmp(r, "<") == 0) {
          if (k + 1 < vals.len && !raw_has_dynamic_expansion(raws.items[k + 1])) {
            char *full = expand_shell_path(work_dir, vals.items[k + 1], home);
            if (is_protected_read_path(full, home)) {
              buf_printf(deny_out,
                         "Shell read of protected path '%s' denied. Use %s so Claude permission rules apply.",
                         vals.items[k + 1], route);
              free(full);
              rc = 2;
              break;
            }
            free(full);
          }
          k++;
          continue;
        }
        if (r[0] == '<' && r[1] != '\0' && r[1] != '<' && r[1] != '(') {
          const char *redir_target = v + 1;
          char *full = expand_shell_path(work_dir, redir_target, home);
          if (is_protected_read_path(full, home)) {
            buf_printf(deny_out,
                       "Shell read of protected path '%s' denied. Use %s so Claude permission rules apply.",
                       redir_target, route);
            free(full);
            rc = 2;
            break;
          }
          free(full);
          continue;
        }
        if (!is_reader) continue;
        if (str_in(v, valued_flags)) {
          k++;
          continue;
        }
        if (v[0] == '-') continue;
        if (raw_has_dynamic_expansion(r)) continue;
        char *full = expand_shell_path(work_dir, v, home);
        if (is_protected_read_path(full, home)) {
          buf_printf(deny_out,
                     "Shell read of protected path '%s' denied. Use %s so Claude permission rules apply.",
                     v, route);
          free(full);
          rc = 2;
          break;
        }
        free(full);
      }
    }
    strlist_free(&raws);
    strlist_free(&vals);
  }

  free_dir_stack(dir_stack, dir_depth);
  free(work_dir);
  strlist_free(&segs);
  free(cmd_no_hd);
  return rc;
}

static int run_search_guard(const JVal *root) {
  if (!root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  const char *cmd = jobj_str(ti, "command");
  if (!cmd || !cmd[0]) return 0;
  char *cwd = get_cwd_fallback(root);
  Buf deny;
  buf_init(&deny);
  int rc = run_search_guard_cmd(cmd, cwd, is_code_mode_call(root), &deny);
  if (rc == 2 && deny.len > 0) fd_printf(STDERR_FILENO, "%s\n", deny.data);
  buf_free(&deny);
  free(cwd);
  return rc;
}

static int run_pr_body_guard(const JVal *root) {
  if (!root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  const char *cmd = jobj_str(ti, "command");
  if (!cmd || !cmd[0]) return 0;
  char *cwd = get_cwd_fallback(root);
  Buf deny;
  buf_init(&deny);
  int rc = run_pr_body_guard_cmd(cmd, cwd, &deny);
  if (rc == 2 && deny.len > 0) fd_printf(STDERR_FILENO, "%s\n", deny.data);
  buf_free(&deny);
  free(cwd);
  return rc;
}

static int run_shell_guard(const JVal *root, bool codex_mode) {
  if (!root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  const char *cmd = jobj_str(ti, "command");
  if (!cmd || !cmd[0]) return 0;
  Buf deny, rjson;
  buf_init(&deny);
  buf_init(&rjson);
  int rc = run_shell_guard_core(root, cmd, false, codex_mode, &deny, NULL, &rjson);
  if (rc == 2 && deny.len > 0) {
    fd_printf(STDERR_FILENO, "%s\n", deny.data);
  } else if (rc == 0 && rjson.len > 0) {
    write_all(STDOUT_FILENO, rjson.data, rjson.len);
  }
  buf_free(&deny);
  buf_free(&rjson);
  return rc;
}

static int run_pre_bash(const JVal *root, bool codex_mode) {
  if (!root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  const char *cmd = jobj_str(ti, "command");
  if (!cmd || !cmd[0]) return 0;
  char *cwd = get_cwd_fallback(root);
  Buf deny, rjson;
  buf_init(&deny);
  buf_init(&rjson);
  char *rewritten = NULL;

  int rc = run_search_guard_cmd(cmd, cwd, is_code_mode_call(root), &deny);
  if (rc == 0 && !codex_mode) rc = run_secret_read_guard_cmd(cmd, cwd, is_code_mode_call(root), &deny);
  if (rc == 0 && !codex_mode) rc = run_secret_read_guard_cmd(typed_cmd, cwd, is_code_mode_call(root), &deny);
  guard_bodies_fully = true;
  if (rc == 0) rc = run_shell_guard_core(root, cmd, false, codex_mode, &deny, &rewritten, &rjson);
  if (rc == 0) rc = run_pr_body_guard_cmd(rewritten ? rewritten : cmd, cwd, &deny);
  if (rc == 0 && !codex_mode && !is_code_mode_call(root) && short_waits_add_up(root, cmd)) {
    buf_printf(&deny, "Short waits over %d seconds in 10 minutes denied. Run the check without the sleep, or stop polling. %s",
               SHORT_WAITS_MAX_SECONDS, wait_advice(false));
    rc = 2;
  }

  if (rc == 2 && deny.len > 0 && !codex_mode) {
    claude_deny(deny.data);
    rc = 0;
  } else if (rc == 2 && deny.len > 0) {
    fd_printf(STDERR_FILENO, "%s\n", deny.data);
  } else if (rc == 0 && rjson.len > 0) {
    write_all(STDOUT_FILENO, rjson.data, rjson.len);
  }
  free(rewritten);
  buf_free(&deny);
  buf_free(&rjson);
  free(cwd);
  return rc;
}

static void agy_allow_overwrite(const char *rewritten) {
  Buf out;
  buf_init(&out);
  buf_put(&out, "{\"decision\":\"allow\",\"overwrite\":{\"CommandLine\":");
  jwrite_str(&out, rewritten);
  buf_put(&out, "}}\n");
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&out);
}

static bool agent_guard_defaults(const char *stype) {
  static const char *const builtin[] = {
    "general-purpose", "claude", "Explore", "Plan", "web-fetch", "statusline-setup", "claude-code-guide",
  };
  if (!stype || !stype[0]) return true;
  for (size_t i = 0; i < sizeof builtin / sizeof builtin[0]; i++) {
    if (strcmp(stype, builtin[i]) == 0) return true;
  }
  return false;
}

static int run_agent_guard(const JVal *root) {
  if (!root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  if (!ti || ti->type != J_OBJ) return 0;
  const char *model = jobj_str(ti, "model");
  if (model && model[0]) return 0;
  const char *stype = jobj_str(ti, "subagent_type");
  if (!agent_guard_defaults(stype)) return 0;
  const char *tier = "sonnet";
  if (stype && (strcmp(stype, "statusline-setup") == 0 || strcmp(stype, "claude-code-guide") == 0)) {
    tier = "haiku";
  }
  Buf out;
  buf_init(&out);
  buf_put(&out, "{\"hookSpecificOutput\":{\"hookEventName\":\"PreToolUse\",\"updatedInput\":{");
  bool first = true;
  bool wrote_model = false;
  for (size_t i = 0; i < ti->u.obj.len; i++) {
    const char *k = ti->u.obj.entries[i].key;
    if (!first) buf_putc(&out, ',');
    first = false;
    jwrite_str(&out, k);
    buf_putc(&out, ':');
    if (strcmp(k, "model") == 0) {
      jwrite_str(&out, tier);
      wrote_model = true;
    } else {
      jwrite_val(&out, ti->u.obj.entries[i].val);
    }
  }
  if (!wrote_model) {
    if (!first) buf_putc(&out, ',');
    buf_put(&out, "\"model\":");
    jwrite_str(&out, tier);
  }
  buf_put(&out, "},\"additionalContext\":");
  Buf ctx;
  buf_init(&ctx);
  buf_printf(&ctx, "agent-guard defaulted subagent model to %s (set explicit model to override).", tier);
  jwrite_str(&out, ctx.data);
  buf_free(&ctx);
  buf_put(&out, "}}\n");
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&out);
  return 0;
}

static int agy_allow(void) {
  fd_printf(STDOUT_FILENO, "{\"decision\":\"allow\"}\n");
  return 0;
}

static void agy_deny(const char *reason) {
  char *s1 = str_replace_all(reason, "the Edit tool", "edit_file");
  char *s2 = str_replace_all(s1, "the Write tool", "write_file");
  char *s3 = str_replace_all(s2, "Edit tool", "edit_file");
  char *s4 = str_replace_all(s3, "Write tool", "write_file");
  free(s1);
  free(s2);
  free(s3);
  Buf out;
  buf_init(&out);
  buf_put(&out, "{\"decision\":\"deny\",\"reason\":");
  jwrite_str(&out, s4);
  buf_put(&out, "}\n");
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&out);
  free(s4);
}

static bool arg_is_present(const JVal *args, const char *key) {
  const JVal *v = jobj_get(args, key);
  if (!v || v->type == J_NULL) return false;
  if (v->type == J_STR) return v->u.s[0] != '\0';
  return true;
}

static int run_read_guard(const JVal *root) {
  if (!root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  if (!ti || ti->type != J_OBJ) return 0;
  if (arg_is_present(ti, "offset") || arg_is_present(ti, "limit")) return 0;
  const char *path = jobj_str(ti, "file_path");
  if (!path || !path[0]) return 0;
  Buf reason;
  buf_init(&reason);
  if (check_oversized_read(path, is_code_mode_call(root), false, &reason)) {
    claude_deny(reason.data);
  }
  buf_free(&reason);
  return 0;
}

static size_t utf8_len(const char *s) {
  size_t n = 0;
  for (; *s; s++) {
    if (((unsigned char)*s & 0xC0) != 0x80) n++;
  }
  return n;
}

static size_t utf8_offset(const char *s, size_t chars) {
  size_t i = 0;
  while (s[i]) {
    if (((unsigned char)s[i] & 0xC0) != 0x80) {
      if (chars == 0) break;
      chars--;
    }
    i++;
  }
  return i;
}

static size_t parse_repl_max_chars(void) {
  const char *v = getenv("REPL_MAX_CHARS");
  if (!v || !v[0]) return 20000;
  char *end = NULL;
  errno = 0;
  long n = strtol(v, &end, 10);
  if (errno != 0 || !end || *end != '\0' || n <= 0) return 20000;
  return (size_t)n;
}

#define REPL_FIELDS 3
static const char *const repl_fields[REPL_FIELDS] = { "result", "stdout", "stderr" };

static char *save_repl_output(const JVal *root, const char *const *texts) {
  const char *transcript = jobj_str(root, "transcript_path");
  const char *id = jobj_str(root, "tool_use_id");
  if (!transcript || transcript[0] != '/' || !id || !id[0]) return NULL;
  for (const char *p = id; *p; p++) {
    if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') return NULL;
  }
  size_t tlen = strlen(transcript);
  if (tlen <= 6 || strcmp(transcript + tlen - 6, ".jsonl") != 0) return NULL;
  Buf path;
  buf_init(&path);
  buf_put_n(&path, transcript, tlen - 6);
  buf_put(&path, "/tool-results");
  if (!mkdir_p(path.data)) {
    buf_free(&path);
    return NULL;
  }
  buf_printf(&path, "/repl-%s.txt", id);
  int fd = open(path.data, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
  if (fd < 0) {
    buf_free(&path);
    return NULL;
  }
  Buf all;
  buf_init(&all);
  for (size_t i = 0; i < REPL_FIELDS; i++) {
    if (!texts[i][0]) continue;
    buf_printf(&all, "== %s ==\n", repl_fields[i]);
    buf_put(&all, texts[i]);
    buf_putc(&all, '\n');
  }
  bool saved = write_all(fd, all.data, all.len);
  buf_free(&all);
  if (close(fd) != 0 || !saved) {
    unlink(path.data);
    buf_free(&path);
    return NULL;
  }
  return buf_take(&path);
}

static void put_capped(Buf *out, const char *text, size_t len, size_t keep, const char *path) {
  size_t head = keep - keep / 3;
  size_t tail = keep - head;
  Buf cut;
  buf_init(&cut);
  buf_put_n(&cut, text, utf8_offset(text, head));
  buf_printf(&cut,
             "\n[repl-cap: %zu of %zu characters shown, middle cut. Read the rest with file('%s').slice(A, N), or return only the fields you need.]\n",
             keep, len, path);
  buf_put(&cut, text + utf8_offset(text, len - tail));
  jwrite_str(out, cut.data);
  buf_free(&cut);
}

static int run_repl_cap(const JVal *root) {
  if (!root || env_nonempty("REPL_CAP_OFF")) return 0;
  const char *event = jobj_str(root, "hook_event_name");
  const char *tool = jobj_str(root, "tool_name");
  if (!event || strcmp(event, "PostToolUse") != 0 || !tool || strcmp(tool, "REPL") != 0) return 0;
  const JVal *resp = jobj_get(root, "tool_response");
  if (!resp || resp->type != J_OBJ) return 0;
  const char *texts[REPL_FIELDS];
  size_t lens[REPL_FIELDS];
  size_t keep[REPL_FIELDS];
  size_t total = 0;
  for (size_t i = 0; i < REPL_FIELDS; i++) {
    const char *s = jobj_str(resp, repl_fields[i]);
    texts[i] = s ? s : "";
    lens[i] = utf8_len(texts[i]);
    keep[i] = 0;
    total += lens[i];
  }
  size_t left = parse_repl_max_chars();
  if (total <= left) return 0;
  bool done[REPL_FIELDS] = { false };
  for (size_t n = REPL_FIELDS; n > 0; n--) {
    size_t min = REPL_FIELDS;
    for (size_t i = 0; i < REPL_FIELDS; i++) {
      if (!done[i] && (min == REPL_FIELDS || lens[i] < lens[min])) min = i;
    }
    size_t share = left / n;
    keep[min] = lens[min] < share ? lens[min] : share;
    left -= keep[min];
    done[min] = true;
  }
  char *path = save_repl_output(root, texts);
  if (!path) return 0;
  Buf out;
  buf_init(&out);
  buf_put(&out, "{\"hookSpecificOutput\":{\"hookEventName\":\"PostToolUse\",\"updatedToolOutput\":{");
  for (size_t e = 0; e < resp->u.obj.len; e++) {
    const JKV *kv = &resp->u.obj.entries[e];
    if (e) buf_putc(&out, ',');
    jwrite_str(&out, kv->key);
    buf_putc(&out, ':');
    size_t i = 0;
    while (i < REPL_FIELDS && strcmp(kv->key, repl_fields[i]) != 0) i++;
    if (i < REPL_FIELDS && kv->val->type == J_STR && keep[i] < lens[i]) {
      put_capped(&out, texts[i], lens[i], keep[i], path);
    } else {
      jwrite_val(&out, kv->val);
    }
  }
  buf_put(&out, "}}}\n");
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&out);
  free(path);
  return 0;
}

static bool is_js_ident(char c) {
  return isalnum((unsigned char)c) || c == '_' || c == '$';
}

static bool is_regex_keyword(const char *s, size_t n) {
  static const char *const kws[] = {
    "return", "case", "throw", "typeof", "void", "in", "of",
    "else", "do", "await", "new", "delete", "yield", NULL
  };
  for (size_t i = 0; kws[i]; i++) {
    if (strlen(kws[i]) == n && memcmp(kws[i], s, n) == 0) return true;
  }
  return false;
}

static bool sh_word_is_assign(const char *w, size_t n) {
  const char *eq = memchr(w, '=', n);
  if (!eq || eq == w) return false;
  if (!isalpha((unsigned char)w[0]) && w[0] != '_') return false;
  for (const char *p = w + 1; p < eq; p++) {
    if (!isalnum((unsigned char)*p) && *p != '_') return false;
  }
  return true;
}

static bool sh_word_is_wrapper(const char *w, size_t n) {
  static const char *const wraps[] = {
    "env", "command", "builtin", "exec", "nohup", "time", "!", "do", "then", "else", NULL
  };
  for (size_t i = 0; wraps[i]; i++) {
    if (strlen(wraps[i]) == n && memcmp(wraps[i], w, n) == 0) return true;
  }
  return false;
}

static bool sh_is_cd_flag(const char *s, size_t n) {
  if (n < 2 || s[0] != '-' || (n == 2 && s[1] == '-')) return false;
  for (size_t i = 1; i < n; i++) {
    if (!strchr("PLe@", s[i])) return false;
  }
  return true;
}

static size_t sh_word_end(const char *s, size_t len, size_t start) {
  size_t i = start;
  bool in_sq = false;
  bool in_dq = false;
  while (i < len) {
    char c = s[i];
    if (in_sq) {
      if (c == '\'') in_sq = false;
      i++;
      continue;
    }
    if (in_dq) {
      if (c == '\\' && i + 1 < len) i += 2;
      else if (c == '"') {
        in_dq = false;
        i++;
      } else {
        i++;
      }
      continue;
    }
    if (c == '\\' && i + 1 < len) {
      i += 2;
      continue;
    }
    if (c == '\'') {
      in_sq = true;
      i++;
      continue;
    }
    if (c == '"') {
      in_dq = true;
      i++;
      continue;
    }
    if (isspace((unsigned char)c) || strchr(";|&(){}", c) != NULL) break;
    i++;
  }
  return i;
}

static int repl_sh_check(const char *s, size_t len) {
  bool in_sq = false;
  bool in_dq = false;
  bool at_start = true;
  bool saw_command = false;
  bool saw_wrapper = false;
  int paren_depth = 0;
  for (size_t i = 0; i < len;) {
    char c = s[i];
    if (in_sq) {
      if (c == '\'') in_sq = false;
      i++;
      continue;
    }
    if (in_dq) {
      if (c == '\\' && i + 1 < len) i += 2;
      else {
        if (c == '"') in_dq = false;
        i++;
      }
      continue;
    }
    if (c == '\\' && i + 1 < len) {
      i += 2;
      at_start = false;
      continue;
    }
    if (c == '\'') {
      in_sq = true;
      at_start = false;
      i++;
      continue;
    }
    if (c == '"') {
      in_dq = true;
      at_start = false;
      i++;
      continue;
    }
    if (c == '(') {
      paren_depth++;
      at_start = true;
      saw_command = false;
      saw_wrapper = false;
      i++;
      continue;
    }
    if (c == ')') {
      if (paren_depth > 0) paren_depth--;
      at_start = true;
      saw_command = false;
      saw_wrapper = false;
      i++;
      continue;
    }
    if (strchr(";|&{}\n", c) != NULL) {
      at_start = true;
      saw_command = false;
      saw_wrapper = false;
      i++;
      continue;
    }
    if (isspace((unsigned char)c)) {
      i++;
      continue;
    }
    if (at_start && c == '#') {
      while (i < len && s[i] != '\n') i++;
      continue;
    }
    if (!at_start) {
      i++;
      continue;
    }
    size_t we = sh_word_end(s, len, i);
    size_t wn = we - i;
    if (sh_word_is_assign(s + i, wn)) {
      i = we;
      continue;
    }
    if (saw_command && wn == 2 && s[i] == '-' && (s[i + 1] == 'v' || s[i + 1] == 'V')) {
      at_start = false;
      saw_command = false;
      saw_wrapper = false;
      i = we;
      continue;
    }
    if (saw_wrapper && wn > 1 && s[i] == '-') {
      i = we;
      continue;
    }
    if (sh_word_is_wrapper(s + i, wn)) {
      saw_command = (wn == 7 && memcmp(s + i, "command", 7) == 0);
      saw_wrapper = true;
      i = we;
      continue;
    }
    saw_command = false;
    saw_wrapper = false;
    size_t arg = we;
    while (arg < len && (s[arg] == ' ' || s[arg] == '\t')) arg++;
    size_t ae = sh_word_end(s, len, arg);
    size_t an = ae - arg;
    if (wn == 2 && memcmp(s + i, "cd", 2) == 0) {
      if (sh_is_cd_flag(s + arg, an)) {
        at_start = false;
        i = we;
        continue;
      }
      return 1;
    }
    if (wn == 1 && s[i] == 'z') {
      bool is_help = (an == 6 && memcmp(s + arg, "--help", 6) == 0) ||
                     (an == 2 && memcmp(s + arg, "-h", 2) == 0);
      if (!is_help && paren_depth == 0) return 2;
      at_start = false;
      i = we;
      continue;
    }
    at_start = false;
    i = we;
  }
  return 0;
}

static size_t skip_js_ws(const char *s, size_t len, size_t i) {
  while (i < len && isspace((unsigned char)s[i])) i++;
  return i;
}

static int scan_repl_js_span(const char *code, size_t len, size_t *pos, bool stop_at_rbrace, int depth) {
  if (depth > 32) return 0;
  size_t i = *pos;
  int brace_depth = 0;
  bool regex_ok = true;
  while (i < len) {
    char c = code[i];
    if (isspace((unsigned char)c)) {
      i++;
      continue;
    }
    if (c == '/' && i + 1 < len && code[i + 1] == '/') {
      i += 2;
      while (i < len && code[i] != '\n') i++;
      continue;
    }
    if (c == '/' && i + 1 < len && code[i + 1] == '*') {
      i += 2;
      while (i + 1 < len && !(code[i] == '*' && code[i + 1] == '/')) i++;
      i = (i + 1 < len) ? i + 2 : len;
      continue;
    }
    if (c == '/' && regex_ok) {
      i++;
      bool in_cls = false;
      while (i < len && code[i] != '\n') {
        if (code[i] == '\\' && i + 1 < len) {
          i += 2;
          continue;
        }
        if (code[i] == '[') in_cls = true;
        else if (code[i] == ']') in_cls = false;
        else if (code[i] == '/' && !in_cls) {
          i++;
          while (i < len && isalpha((unsigned char)code[i])) i++;
          break;
        }
        i++;
      }
      regex_ok = false;
      continue;
    }
    if (c == '\'' || c == '"') {
      char q = c;
      i++;
      while (i < len && code[i] != q) {
        if (code[i] == '\\' && i + 1 < len) i += 2;
        else i++;
      }
      if (i < len) i++;
      regex_ok = false;
      continue;
    }
    if (c == '`') {
      i++;
      while (i < len) {
        if (code[i] == '\\' && i + 1 < len) {
          i += 2;
          continue;
        }
        if (code[i] == '`') {
          i++;
          break;
        }
        if (code[i] == '$' && i + 1 < len && code[i + 1] == '{') {
          i += 2;
          int sub = scan_repl_js_span(code, len, &i, true, depth + 1);
          if (sub != 0) {
            *pos = i;
            return sub;
          }
          continue;
        }
        i++;
      }
      regex_ok = false;
      continue;
    }
    if (c == '{') {
      brace_depth++;
      regex_ok = true;
      i++;
      continue;
    }
    if (c == '}') {
      if (stop_at_rbrace && brace_depth == 0) {
        *pos = i + 1;
        return 0;
      }
      if (brace_depth > 0) brace_depth--;
      regex_ok = true;
      i++;
      continue;
    }
    if (c == '.' && i + 4 <= len && memcmp(code + i, ".cwd", 4) == 0 &&
        (i + 4 == len || !is_js_ident(code[i + 4]))) {
      size_t p = skip_js_ws(code, len, i + 4);
      if (p < len && code[p] == '(') {
        size_t q = skip_js_ws(code, len, p + 1);
        if (q < len && code[q] != ')') {
          *pos = i;
          return 1;
        }
      }
      i += 4;
      regex_ok = false;
      continue;
    }
    if (c == '$' && (i == 0 || (!is_js_ident(code[i - 1]) && code[i - 1] != '.'))) {
      size_t p = skip_js_ws(code, len, i + 1);
      if (p < len && code[p] == '`') {
        Buf sh;
        buf_init(&sh);
        i = p + 1;
        while (i < len) {
          if (code[i] == '\\' && i + 1 < len) {
            buf_put_n(&sh, code + i, 2);
            i += 2;
            continue;
          }
          if (code[i] == '`') {
            i++;
            break;
          }
          if (code[i] == '$' && i + 1 < len && code[i + 1] == '{') {
            buf_putc(&sh, 'X');
            i += 2;
            int sub = scan_repl_js_span(code, len, &i, true, depth + 1);
            if (sub != 0) {
              buf_free(&sh);
              *pos = i;
              return sub;
            }
            continue;
          }
          buf_putc(&sh, code[i++]);
        }
        int sc = repl_sh_check(sh.data, sh.len);
        buf_free(&sh);
        if (sc == 1) {
          *pos = i;
          return 2;
        }
        if (sc == 2) {
          *pos = i;
          return 3;
        }
        regex_ok = false;
        continue;
      }
      if (p < len && code[p] == '(') {
        size_t qpos = skip_js_ws(code, len, p + 1);
        if (qpos < len && (code[qpos] == '\'' || code[qpos] == '"')) {
          char q = code[qpos];
          Buf sh;
          buf_init(&sh);
          size_t j = qpos + 1;
          while (j < len && code[j] != q) {
            if (code[j] == '\\' && j + 1 < len) {
              char nx = code[j + 1];
              if (nx == 'n') buf_putc(&sh, '\n');
              else if (nx == 'r') buf_putc(&sh, '\r');
              else if (nx == 't') buf_putc(&sh, '\t');
              else buf_putc(&sh, nx);
              j += 2;
            } else {
              buf_putc(&sh, code[j++]);
            }
          }
          int sc = repl_sh_check(sh.data, sh.len);
          buf_free(&sh);
          if (sc == 1) {
            *pos = j;
            return 2;
          }
          if (sc == 2) {
            *pos = j;
            return 3;
          }
        }
      }
      i++;
      regex_ok = false;
      continue;
    }
    if (is_js_ident(c)) {
      size_t s = i;
      while (i < len && is_js_ident(code[i])) i++;
      regex_ok = is_regex_keyword(code + s, i - s);
      continue;
    }
    if (strchr("([,:;!&|?~^+-*%<>=", c) != NULL) regex_ok = true;
    else if (c == ')' || c == ']') regex_ok = false;
    i++;
  }
  *pos = i;
  return 0;
}

static int run_repl_guard(const JVal *root) {
  if (!root || env_nonempty("REPL_GUARD_OFF")) return 0;
  const char *event = jobj_str(root, "hook_event_name");
  const char *tool = jobj_str(root, "tool_name");
  if (!event || strcmp(event, "PreToolUse") != 0 || !tool || strcmp(tool, "REPL") != 0) return 0;
  const char *code = jobj_str(jobj_get(root, "tool_input"), "code");
  if (!code || !code[0]) return 0;
  size_t pos = 0;
  int hit = scan_repl_js_span(code, strlen(code), &pos, false, 0);
  if (hit == 1) {
    claude_deny("REPL .cwd(dir) compiles to legacy 'cd' and drifts the persistent shell. Use tool flags ('jj -R DIR', 'git -C DIR', 'bun --cwd DIR', 'make -C DIR') or a subshell $`(z ${DIR} && CMD)`.");
  } else if (hit == 2) {
    claude_deny("Legacy 'cd' in REPL $ denied. Use tool flags ('jj -R DIR', 'git -C DIR', 'bun --cwd DIR', 'make -C DIR') or a subshell $`(z ${DIR} && CMD)`.");
  } else if (hit == 3) {
    claude_deny("Top-level $`z DIR && CMD` in REPL mutates the persistent shell cwd, causing Claude Code to prepend legacy 'cd <session> &&' to the next command. Wrap it in a subshell: $`(z ${DIR} && CMD)` (or use 'jj -R DIR', 'git -C DIR', 'bun --cwd DIR', 'make -C DIR').");
  }
  return 0;
}

#define SWEEP_COMMAND_CHARS 160
#define SWEEP_REASK_SECONDS 1800

static char *sweep_state_path(const JVal *root) {
  const char *transcript = jobj_str(root, "transcript_path");
  size_t len = transcript ? strlen(transcript) : 0;
  if (len <= 6 || transcript[0] != '/' || strcmp(transcript + len - 6, ".jsonl") != 0) return NULL;
  Buf path;
  buf_init(&path);
  buf_put_n(&path, transcript, len - 6);
  if (!mkdir_p(path.data)) {
    buf_free(&path);
    return NULL;
  }
  buf_put(&path, "/task-sweep");
  return buf_take(&path);
}

static bool sweep_asked_recently(const char *state, const char *id, long long now) {
  size_t len = strlen(id);
  for (const char *line = state; line && *line;) {
    if (strncmp(line, id, len) == 0 && line[len] == ' ' &&
        now - strtoll(line + len + 1, NULL, 10) < SWEEP_REASK_SECONDS) return true;
    line = strchr(line, '\n');
    if (line) line++;
  }
  return false;
}

static int run_task_sweep(const JVal *root) {
  if (!root || env_nonempty("TASK_SWEEP_OFF")) return 0;
  const char *event = jobj_str(root, "hook_event_name");
  const JVal *tasks = jobj_get(root, "background_tasks");
  if (!event || strcmp(event, "Stop") != 0 || !tasks || tasks->type != J_ARR) return 0;
  char *path = sweep_state_path(root);
  if (!path) return 0;
  char *state = read_file_all(path, NULL);
  long long now = (long long)time(NULL);
  Buf asked, reason;
  buf_init(&asked);
  buf_init(&reason);
  buf_put(&reason, "These background shell tasks are still running as you end the turn:\n");
  for (size_t i = 0; i < tasks->u.arr.len; i++) {
    const JVal *task = tasks->u.arr.items[i];
    const char *type = jobj_str(task, "type");
    const char *status = jobj_str(task, "status");
    const char *id = jobj_str(task, "id");
    const char *command = jobj_str(task, "command");
    if (!type || strcmp(type, "shell") != 0 || !status || strcmp(status, "running") != 0) continue;
    if (!id || !id[0] || strpbrk(id, " \n") || sweep_asked_recently(state, id, now)) continue;
    buf_printf(&asked, "%s %lld\n", id, now);
    if (!command) command = "";
    bool cut = utf8_len(command) > SWEEP_COMMAND_CHARS;
    buf_printf(&reason, "- %s: ", id);
    buf_put_n(&reason, command, cut ? utf8_offset(command, SWEEP_COMMAND_CHARS) : strlen(command));
    buf_put(&reason, cut ? "...\n" : "\n");
  }
  free(state);
  bool saved = false;
  if (asked.len > 0) {
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0600);
    if (fd >= 0) {
      saved = write_all(fd, asked.data, asked.len);
      if (close(fd) != 0) saved = false;
    }
  }
  if (saved) {
    buf_put(&reason,
            "Stop each one you started and no longer need with TaskStop (tools.TaskStop({task_id}) in a REPL script). "
            "Keep one only if the user is using it or you are waiting for its result. "
            "The user already has your answer, so reply with one line naming what you stopped and what you kept.");
    Buf out;
    buf_init(&out);
    buf_put(&out, "{\"decision\":\"block\",\"reason\":");
    jwrite_str(&out, reason.data);
    buf_put(&out, "}\n");
    write_all(STDOUT_FILENO, out.data, out.len);
    buf_free(&out);
  }
  buf_free(&asked);
  buf_free(&reason);
  free(path);
  return 0;
}

static int run_external_guard(const char *script_path, const char *payload, Buf *reason_out) {
  int in_pipe[2], err_pipe[2];
  if (pipe(in_pipe) != 0) return 0;
  if (pipe(err_pipe) != 0) {
    close(in_pipe[0]);
    close(in_pipe[1]);
    return 0;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(in_pipe[0]);
    close(in_pipe[1]);
    close(err_pipe[0]);
    close(err_pipe[1]);
    return 0;
  }
  if (pid == 0) {
    close(in_pipe[1]);
    close(err_pipe[0]);
    dup2(in_pipe[0], STDIN_FILENO);
    dup2(err_pipe[1], STDERR_FILENO);
    close(in_pipe[0]);
    close(err_pipe[1]);
    int devnull = open("/dev/null", 2);
    if (devnull >= 0) {
      dup2(devnull, STDOUT_FILENO);
      close(devnull);
    }
    char *argv[] = { "bash", (char *)script_path, NULL };
    execvp("bash", argv);
    _exit(127);
  }
  close(in_pipe[0]);
  close(err_pipe[1]);
  size_t plen = strlen(payload);
  size_t off = 0;
  while (off < plen) {
    ssize_t w = write(in_pipe[1], payload + off, plen - off);
    if (w > 0) off += (size_t)w;
    else if (errno != EINTR) break;
  }
  close(in_pipe[1]);
  size_t rlen = 0;
  char *err = read_fd_all(err_pipe[0], &rlen);
  close(err_pipe[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  if (WIFEXITED(status) && WEXITSTATUS(status) == 2) {
    while (rlen > 0 && (err[rlen - 1] == '\n' || err[rlen - 1] == '\r')) err[--rlen] = '\0';
    buf_put(reason_out, err);
    free(err);
    return 2;
  }
  free(err);
  return 0;
}

static bool has_codedb_status_not_indexed(const char *cwd) {
  int pipefd[2];
  if (pipe(pipefd) != 0) return false;
  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return false;
  }
  if (pid == 0) {
    close(pipefd[0]);
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
    int devnull = open("/dev/null", 2);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      close(devnull);
    }
    char *argv[] = { "codedb", (char *)cwd, "status", NULL };
    execvp("codedb", argv);
    _exit(127);
  }
  close(pipefd[1]);
  char *out = read_fd_all(pipefd[0], NULL);
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  bool hit = (out && strstr(out, "not indexed") != NULL);
  free(out);
  return hit;
}

static void spawn_codedb_reindex(const char *cwd) {
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    int devnull = open("/dev/null", 2);
    if (devnull >= 0) {
      dup2(devnull, STDIN_FILENO);
      dup2(devnull, STDOUT_FILENO);
      dup2(devnull, STDERR_FILENO);
      if (devnull > 2) close(devnull);
    }
    char *argv[] = { "codedb", (char *)cwd, "reindex", NULL };
    execvp("codedb", argv);
    _exit(127);
  }
}

static void agy_snapshot(const char *cwd) {
  static const char *const markers[] = {
    ".jj", ".git", "AGENTS.md", "CLAUDE.md", "GLOSSARY.md", "flake.nix", "justfile",
    "hk.pkl", "package.json", "tsconfig.json", "Package.swift", "Cargo.toml",
    "go.mod", "pyproject.toml", "build.zig", "codedb.snapshot", "src", "lib",
    "pkgs", "modules", "tools", "cmd", "internal", "apps", "packages", "scripts",
    "docs", "tests"
  };
  Buf msg;
  buf_init(&msg);
  bool any_marker = false;
  bool has_jj = false;
  bool has_git = false;
  bool has_snap = false;
  Buf path;
  buf_init(&path);
  for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); i++) {
    path.len = 0;
    buf_printf(&path, "%s/%s", cwd, markers[i]);
    struct stat mst;
    if (stat(path.data, &mst) == 0) {
      if (!any_marker) {
        buf_put(&msg, "Workspace markers:");
        any_marker = true;
      }
      bool is_dir = (markers[i][0] != '.' && S_ISDIR(mst.st_mode));
      buf_printf(&msg, " %s%s", markers[i], is_dir ? "/" : "");
      if (strcmp(markers[i], ".jj") == 0) has_jj = true;
      if (strcmp(markers[i], ".git") == 0) has_git = true;
      if (strcmp(markers[i], "codedb.snapshot") == 0) has_snap = true;
    }
  }
  if (!any_marker) {
    fd_printf(STDOUT_FILENO, "{}\n");
    buf_free(&path);
    buf_free(&msg);
    return;
  }
  if (has_git) {
    path.len = 0;
    buf_printf(&path, "%s/.git/HEAD", cwd);
    char *head = read_file_all(path.data, NULL);
    size_t len = head ? strcspn(head, "\n") : 0;
    if (len > 127) len = 127;
    while (len > 0 && head[len - 1] == '\r') len--;
    if (len > 0) buf_printf(&msg, "\nVCS: %s (%.*s)", has_jj ? "jj+git" : "git", (int)len, head);
    free(head);
  } else if (has_jj) {
    buf_put(&msg, "\nVCS: jj");
  }
  if (has_snap) {
    buf_put(&msg, " | Index: codedb.snapshot ready");
  } else if (has_jj || has_git) {
    buf_put(&msg, " | Index: codedb warming");
  }
  Buf out;
  buf_init(&out);
  buf_put(&out, "{\"injectSteps\":[{\"systemMessage\":{\"systemMessage\":");
  jwrite_str(&out, msg.data);
  buf_put(&out, "}}]}\n");
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&out);
  buf_free(&path);
  buf_free(&msg);
}

static bool runs_tui(const char *cmd) {
  regex_t re;
  if (regcomp(&re, "(^|[;&|(])[[:space:]]*(btm|top|htop|less|more|watch|vi|vim|nvim)([[:space:]]|$)",
              REG_EXTENDED | REG_NEWLINE) != 0) return false;
  char *code = strip_heredocs(cmd);
  regmatch_t m[3];
  size_t off = 0;
  bool hit = false;
  while (!hit && code[off] && regexec(&re, code + off, 3, m, off ? REG_NOTBOL : 0) == 0) {
    size_t at = off + (size_t)m[2].rm_so;
    hit = !offset_in_quotes(code, at);
    off = at + 1;
  }
  regfree(&re);
  free(code);
  return hit;
}

static int run_agy_guard(const JVal *root, int argc, char **argv) {
  if (!root) return agy_allow();
  const char *ev = jobj_str(root, "hookEventName");
  if (!ev || !ev[0]) ev = "PreToolUse";

  const JVal *tc = jobj_get(root, "toolCall");
  const JVal *targs = jobj_get(tc, "args");
  const char *cwd = jobj_str(root, "cwd");
  if (!cwd || !cwd[0]) cwd = jobj_str(targs, "Cwd");
  if (!cwd || !cwd[0]) {
    const JVal *wps = jobj_get(root, "workspacePaths");
    if (wps && wps->type == J_ARR && wps->u.arr.len > 0 && wps->u.arr.items[0]->type == J_STR) {
      cwd = wps->u.arr.items[0]->u.s;
    }
  }
  if (!cwd) cwd = "";

  if (strcmp(ev, "SessionStart") == 0) {
    if (cwd[0]) {
      Buf gp, jp, sp;
      buf_init(&gp);
      buf_init(&jp);
      buf_init(&sp);
      buf_printf(&gp, "%s/.git", cwd);
      buf_printf(&jp, "%s/.jj", cwd);
      buf_printf(&sp, "%s/codedb.snapshot", cwd);
      struct stat st;
      if ((lstat(gp.data, &st) == 0 || lstat(jp.data, &st) == 0) &&
          lstat(sp.data, &st) != 0 && has_codedb_status_not_indexed(cwd)) {
        spawn_codedb_reindex(cwd);
      }
      buf_free(&gp);
      buf_free(&jp);
      buf_free(&sp);
      agy_snapshot(cwd);
    } else {
      fd_printf(STDOUT_FILENO, "{}\n");
    }
    return 0;
  }

  const char *tool = jobj_str(tc, "name");
  if (!tool) return agy_allow();
  guards_other_agent = true;

  if (strcmp(tool, "read_file") == 0 || strcmp(tool, "view_file") == 0) {
    if (env_nonempty("SEARCH_GUARD_OFF")) return agy_allow();
    if (arg_is_present(targs, "StartLine") || arg_is_present(targs, "EndLine") ||
        arg_is_present(targs, "ByteOffset") || arg_is_present(targs, "ContentOffset")) {
      return agy_allow();
    }
    const char *target = jobj_str(targs, "Path");
    if (!target || !target[0]) target = jobj_str(targs, "AbsolutePath");
    if (!target || !target[0]) return agy_allow();
    Buf reason;
    buf_init(&reason);
    if (check_oversized_read(target, false, true, &reason)) {
      agy_deny(reason.data);
      buf_free(&reason);
      return 0;
    }
    buf_free(&reason);
    if (!has_agy_read_ext(target)) return agy_allow();
    if (count_file_lines(target) > parse_max_lines()) {
      const char *outline = re_match_line(target, "[.](ts|tsx|swift)$", 0)
        ? "vesalius outline FILE" : "codedb DIR outline FILE";
      fd_printf(STDOUT_FILENO, "{\"decision\":\"allow\",\"reason\":\"Large file. Use %s then read the needed span with StartLine and EndLine.\"}\n", outline);
      return 0;
    }
    return agy_allow();
  }

  if (strcmp(tool, "run_command") != 0) return agy_allow();
  const char *cmd = jobj_str(targs, "CommandLine");
  if (!cmd || !cmd[0]) return agy_allow();

  if (runs_tui(cmd)) {
    agy_deny("Interactive TUI blocked; use one-shot: 'procs --sortd cpu | head -n 20', 'bat -pp -r A:B FILE'.");
    return 0;
  }

  const char *default_guards[2] = { "search-guard", "shell-guard" };
  const char *const *guards = (argc > 0) ? (const char *const *)argv : default_guards;
  int n_guards = (argc > 0) ? argc : 2;

  Buf claude_payload;
  buf_init(&claude_payload);
  buf_put(&claude_payload, "{\"hook_event_name\":\"PreToolUse\",\"tool_name\":\"Bash\",\"tool_input\":{\"command\":");
  jwrite_str(&claude_payload, cmd);
  buf_put(&claude_payload, "},\"cwd\":");
  jwrite_str(&claude_payload, cwd);
  buf_put(&claude_payload, "}");
  JVal *croot = jparse(claude_payload.data);

  char *active_cmd = xstrdup(cmd);
  char *rewritten_cmd = NULL;

  for (int i = 0; i < n_guards; i++) {
    const char *g = guards[i];
    const char *base = strrchr(g, '/');
    base = base ? base + 1 : g;
    struct stat st;
    Buf reason;
    buf_init(&reason);
    int grc = 0;
    if (strcmp(base, "search-guard") == 0 || strcmp(base, "search-guard.sh") == 0) {
      grc = run_search_guard_cmd(active_cmd, cwd[0] ? cwd : ".", false, &reason);
    } else if (strcmp(base, "shell-guard") == 0 || strcmp(base, "shell-guard.sh") == 0) {
      Buf p1;
      buf_init(&p1);
      buf_put(&p1, "{\"hook_event_name\":\"PreToolUse\",\"tool_name\":\"Bash\",\"tool_input\":{\"command\":");
      jwrite_str(&p1, active_cmd);
      buf_put(&p1, "},\"cwd\":");
      jwrite_str(&p1, cwd);
      buf_put(&p1, "}");
      JVal *r1 = jparse(p1.data);
      char *rw = NULL;
      Buf rw_deny;
      buf_init(&rw_deny);
      int rw_rc = run_shell_guard_core(r1, active_cmd, false, false, &rw_deny, &rw, NULL);
      jval_free(r1);
      buf_free(&p1);

      const char *candidate = (rw_rc == 0 && rw) ? rw : active_cmd;
      Buf p2;
      buf_init(&p2);
      buf_put(&p2, "{\"hook_event_name\":\"PreToolUse\",\"tool_name\":\"Bash\",\"tool_input\":{\"command\":");
      jwrite_str(&p2, candidate);
      buf_put(&p2, "},\"cwd\":");
      jwrite_str(&p2, cwd);
      buf_put(&p2, "}");
      JVal *r2 = jparse(p2.data);
      grc = run_shell_guard_core(r2, candidate, true, false, &reason, NULL, NULL);
      jval_free(r2);
      buf_free(&p2);

      if (grc == 0 && rw_rc == 0 && rw) {
        free(active_cmd);
        active_cmd = xstrdup(rw);
        free(rewritten_cmd);
        rewritten_cmd = xstrdup(rw);
      } else if (grc == 2 && reason.len == 0 && rw_deny.len > 0) {
        buf_put(&reason, rw_deny.data);
      }
      buf_free(&rw_deny);
      free(rw);
    } else if (strcmp(base, "pr-body-guard") == 0 || strcmp(base, "pr-body-guard.sh") == 0) {
      grc = run_pr_body_guard_cmd(active_cmd, cwd[0] ? cwd : ".", &reason);
    } else if (stat(g, &st) == 0) {
      Buf ext_payload;
      buf_init(&ext_payload);
      buf_put(&ext_payload, "{\"hook_event_name\":\"PreToolUse\",\"tool_name\":\"Bash\",\"tool_input\":{\"command\":");
      jwrite_str(&ext_payload, active_cmd);
      buf_put(&ext_payload, "},\"cwd\":");
      jwrite_str(&ext_payload, cwd);
      buf_put(&ext_payload, "}");
      grc = run_external_guard(g, ext_payload.data, &reason);
      buf_free(&ext_payload);
    }
    if (grc == 2 && reason.len > 0) {
      agy_deny(reason.data);
      buf_free(&reason);
      free(active_cmd);
      free(rewritten_cmd);
      jval_free(croot);
      buf_free(&claude_payload);
      return 0;
    }
    buf_free(&reason);
  }

  free(active_cmd);
  jval_free(croot);
  buf_free(&claude_payload);
  if (rewritten_cmd && strcmp(rewritten_cmd, cmd) != 0) {
    agy_allow_overwrite(rewritten_cmd);
    free(rewritten_cmd);
    return 0;
  }
  free(rewritten_cmd);
  return agy_allow();
}

static char *git_head_name(const char *cwd) {
  int pipefd[2];
  if (pipe(pipefd) != 0) return NULL;
  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return NULL;
  }
  if (pid == 0) {
    close(pipefd[0]);
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) dup2(devnull, STDERR_FILENO);
    const char *argv[] = { "git", "-C", cwd, "rev-parse", "--abbrev-ref", "HEAD", NULL };
    execvp("git", (char *const *)argv);
    _exit(127);
  }
  close(pipefd[1]);
  size_t len = 0;
  char *out = read_fd_all(pipefd[0], &len);
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    free(out);
    return NULL;
  }
  while (len > 0 && out[len - 1] == '\n') out[--len] = '\0';
  return out;
}

static const JVal *jobj_given(const JVal *obj, const char *key) {
  const JVal *v = jobj_get(obj, key);
  if (!v || v->type == J_NULL || (v->type == J_BOOL && !v->u.b)) return NULL;
  return v;
}

static const char *scalar_text(const JVal *v) {
  return v && (v->type == J_STR || v->type == J_NUM) ? v->u.s : "";
}

#define SGR_RESET "\033[0m"
#define SGR_DIM "\033[2m"
#define SGR_GREEN "\033[32m"
#define SGR_YELLOW "\033[33m"
#define SGR_RED "\033[31m"
#define SGR_MAGENTA "\033[35m"

static bool put_context_bar(Buf *out, const char *used) {
  const int cells = 10;
  if (!used[0]) {
    buf_put(out, SGR_DIM);
    for (int i = 0; i < cells; i++) buf_put(out, "░");
    buf_put(out, SGR_RESET " " SGR_DIM "–%" SGR_RESET);
    return true;
  }
  int whole = (int)strcspn(used, ".");
  char *end = NULL;
  errno = 0;
  long pct = strtol(used, &end, 10);
  if (end == used || end != used + whole || errno != 0) return false;
  if (pct > 100) pct = 100;
  if (pct < 0) pct = 0;
  long filled = (pct * cells + 50) / 100;
  const char *color = filled >= 8 ? SGR_RED : filled >= 6 ? SGR_YELLOW : SGR_GREEN;
  buf_put(out, color);
  for (long i = 0; i < filled; i++) buf_put(out, "█");
  buf_put(out, SGR_DIM);
  for (long i = filled; i < cells; i++) buf_put(out, "░");
  buf_printf(out, SGR_RESET " %s%.*s%%" SGR_RESET, color, whole, used);
  return true;
}

static void put_cost(Buf *out, const char *cost) {
  if (!cost[0] || strcmp(cost, "0") == 0) return;
  double usd = strtod(cost, NULL);
  buf_put(out, " " SGR_DIM "|" SGR_RESET " " SGR_DIM);
  if (usd < 0.01) {
    buf_put(out, "<$0.01");
  } else {
    buf_printf(out, "$%.2f", usd);
  }
  buf_put(out, SGR_RESET);
}

static int run_statusline(const JVal *root) {
  if (!root) return 1;
  const JVal *dir = jobj_given(jobj_get(root, "workspace"), "current_dir");
  if (!dir) dir = jobj_given(root, "cwd");
  const char *cwd = scalar_text(dir);
  const char *used = scalar_text(jobj_given(jobj_get(root, "context_window"), "used_percentage"));
  const char *cost = scalar_text(jobj_given(jobj_get(root, "cost"), "total_cost_usd"));

  char *branch = cwd[0] ? git_head_name(cwd) : NULL;
  Buf out;
  buf_init(&out);
  if (branch) buf_printf(&out, SGR_MAGENTA "%s" SGR_RESET, branch);
  free(branch);
  buf_put(&out, "  ");
  bool ok = put_context_bar(&out, used);
  if (ok) {
    put_cost(&out, cost);
    fd_printf(STDOUT_FILENO, "%s\n", out.data);
  }
  buf_free(&out);
  return ok ? 0 : 1;
}

int main(int argc, char **argv) {
  const char *raw_cmd = (argc > 0) ? base_name(argv[0]) : "claude-hooks";
  int arg_idx = 1;
  if (strcmp(raw_cmd, "claude-hooks") == 0) {
    if (argc < 2) {
      fd_printf(STDERR_FILENO, "usage: claude-hooks <subcommand> [args...]\n");
      return 2;
    }
    raw_cmd = argv[1];
    arg_idx = 2;
  }
  size_t clen = strlen(raw_cmd);
  if (clen > 3 && strcmp(raw_cmd + clen - 3, ".sh") == 0) clen -= 3;
  char *cmd = xstrdup_n(raw_cmd, clen);

  char *raw = read_fd_all(STDIN_FILENO, NULL);
  JVal *root = jparse(raw);
  free(raw);
  const JVal *command = jobj_get(jobj_get(root, "tool_input"), "command");
  if (!command) command = jobj_get(jobj_get(jobj_get(root, "toolCall"), "args"), "CommandLine");
  if (command && command->type == J_STR) typed_cmd = join_continuations(command->u.s);

  bool codex_mode = (arg_idx < argc && strcmp(argv[arg_idx], "--codex") == 0);
  int rc = 0;
  if (strcmp(cmd, "shell-routing") == 0) {
    rc = run_shell_routing(root, codex_mode);
  } else if (strcmp(cmd, "pre-bash") == 0) {
    rc = run_pre_bash(root, codex_mode);
  } else if (strcmp(cmd, "shell-guard") == 0) {
    rc = run_shell_guard(root, codex_mode);
  } else if (strcmp(cmd, "search-guard") == 0) {
    rc = run_search_guard(root);
  } else if (strcmp(cmd, "pr-body-guard") == 0) {
    rc = run_pr_body_guard(root);
  } else if (strcmp(cmd, "browser-file-guard") == 0) {
    rc = run_browser_file_guard(root);
  } else if (strcmp(cmd, "context-handoff") == 0) {
    rc = run_context_handoff(root, (arg_idx < argc) ? argv[arg_idx] : NULL);
  } else if (strcmp(cmd, "agent-guard") == 0) {
    rc = run_agent_guard(root);
  } else if (strcmp(cmd, "read-guard") == 0) {
    rc = run_read_guard(root);
  } else if (strcmp(cmd, "repl-cap") == 0) {
    rc = run_repl_cap(root);
  } else if (strcmp(cmd, "repl-guard") == 0) {
    rc = run_repl_guard(root);
  } else if (strcmp(cmd, "task-sweep") == 0) {
    rc = run_task_sweep(root);
  } else if (strcmp(cmd, "statusline") == 0) {
    rc = run_statusline(root);
  } else if (strcmp(cmd, "agy-guard") == 0) {
    rc = run_agy_guard(root, argc - arg_idx, argv + arg_idx);
  } else {
    fd_printf(STDERR_FILENO, "claude-hooks: unknown subcommand '%s'\n", cmd);
    rc = 2;
  }

  free(cmd);
  jval_free(root);
  return rc;
}
