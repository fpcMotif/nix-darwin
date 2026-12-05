#define _POSIX_C_SOURCE 200809L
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
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void *xmalloc(size_t n) {
  void *p = malloc(n ? n : 1);
  if (!p) abort();
  return p;
}

static void *xrealloc(void *p, size_t n) {
  void *q = realloc(p, n ? n : 1);
  if (!q) abort();
  return q;
}

static char *xstrdup_n(const char *s, size_t n) {
  char *p = xmalloc(n + 1);
  if (n) memcpy(p, s, n);
  p[n] = '\0';
  return p;
}

static char *xstrdup(const char *s) {
  return xstrdup_n(s, strlen(s));
}

typedef struct {
  char *data;
  size_t len;
  size_t cap;
} Buf;

static void buf_init(Buf *b) {
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
}

static void buf_free(Buf *b) {
  free(b->data);
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
}

static void buf_reserve(Buf *b, size_t extra) {
  size_t need = b->len + extra + 1;
  if (need <= b->cap) return;
  size_t ncap = b->cap ? b->cap * 2 : 256;
  while (ncap < need) ncap *= 2;
  b->data = xrealloc(b->data, ncap);
  b->cap = ncap;
}

static void buf_put_n(Buf *b, const char *s, size_t n) {
  buf_reserve(b, n);
  if (n) memcpy(b->data + b->len, s, n);
  b->len += n;
  b->data[b->len] = '\0';
}

static void buf_put(Buf *b, const char *s) {
  buf_put_n(b, s, strlen(s));
}

static void buf_putc(Buf *b, char c) {
  buf_reserve(b, 1);
  b->data[b->len++] = c;
  b->data[b->len] = '\0';
}

static void buf_printf(Buf *b, const char *fmt, ...) {
  va_list ap, ap2;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (n >= 0) {
    buf_reserve(b, (size_t)n);
    vsnprintf(b->data + b->len, (size_t)n + 1, fmt, ap2);
    b->len += (size_t)n;
  }
  va_end(ap2);
}

static char *buf_take(Buf *b) {
  if (!b->data) return xstrdup("");
  char *out = b->data;
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
  return out;
}

static bool env_nonempty(const char *name) {
  const char *v = getenv(name);
  return v && v[0] != '\0';
}

static char *read_fd_all(int fd, size_t *out_len) {
  Buf b;
  buf_init(&b);
  char tmp[8192];
  for (;;) {
    ssize_t r = read(fd, tmp, sizeof(tmp));
    if (r > 0) {
      buf_put_n(&b, tmp, (size_t)r);
    } else if (r == 0) {
      break;
    } else if (errno != EINTR) {
      break;
    }
  }
  if (out_len) *out_len = b.len;
  return buf_take(&b);
}

static char *read_file_all(const char *path, size_t *out_len) {
  struct stat st;
  if (stat(path, &st) != 0 || S_ISDIR(st.st_mode)) return NULL;
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  Buf b;
  buf_init(&b);
  char tmp[16384];
  for (;;) {
    size_t r = fread(tmp, 1, sizeof(tmp), f);
    if (r > 0) buf_put_n(&b, tmp, r);
    if (r < sizeof(tmp)) {
      if (ferror(f)) {
        fclose(f);
        buf_free(&b);
        return NULL;
      }
      break;
    }
  }
  fclose(f);
  if (out_len) *out_len = b.len;
  return buf_take(&b);
}

typedef enum {
  J_NULL,
  J_BOOL,
  J_NUM,
  J_STR,
  J_ARR,
  J_OBJ
} JType;

typedef struct JVal JVal;

typedef struct {
  char *key;
  JVal *val;
} JKV;

struct JVal {
  JType type;
  union {
    bool b;
    char *s;
    struct {
      JVal **items;
      size_t len;
    } arr;
    struct {
      JKV *entries;
      size_t len;
    } obj;
  } u;
};

static JVal *jval_new(JType t) {
  JVal *v = xmalloc(sizeof(JVal));
  memset(v, 0, sizeof(*v));
  v->type = t;
  return v;
}

static void jval_free(JVal *v) {
  if (!v) return;
  switch (v->type) {
    case J_NUM:
    case J_STR:
      free(v->u.s);
      break;
    case J_ARR:
      for (size_t i = 0; i < v->u.arr.len; i++) jval_free(v->u.arr.items[i]);
      free(v->u.arr.items);
      break;
    case J_OBJ:
      for (size_t i = 0; i < v->u.obj.len; i++) {
        free(v->u.obj.entries[i].key);
        jval_free(v->u.obj.entries[i].val);
      }
      free(v->u.obj.entries);
      break;
    default:
      break;
  }
  free(v);
}

typedef struct {
  const char *p;
} JParser;

static void jskip_ws(JParser *jp) {
  while (*jp->p == ' ' || *jp->p == '\t' || *jp->p == '\n' || *jp->p == '\r') jp->p++;
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static bool parse_hex4(const char *p, uint32_t *out) {
  uint32_t v = 0;
  for (int i = 0; i < 4; i++) {
    int d = hex_val(p[i]);
    if (d < 0) return false;
    v = (v << 4) | (uint32_t)d;
  }
  *out = v;
  return true;
}

static void buf_put_utf8(Buf *b, uint32_t cp) {
  if (cp == 0) {
    return;
  } else if (cp <= 0x7F) {
    buf_putc(b, (char)cp);
  } else if (cp <= 0x7FF) {
    buf_putc(b, (char)(0xC0 | (cp >> 6)));
    buf_putc(b, (char)(0x80 | (cp & 0x3F)));
  } else if (cp <= 0xFFFF) {
    buf_putc(b, (char)(0xE0 | (cp >> 12)));
    buf_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
    buf_putc(b, (char)(0x80 | (cp & 0x3F)));
  } else if (cp <= 0x10FFFF) {
    buf_putc(b, (char)(0xF0 | (cp >> 18)));
    buf_putc(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
    buf_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
    buf_putc(b, (char)(0x80 | (cp & 0x3F)));
  }
}

static char *jparse_raw_str(JParser *jp) {
  if (*jp->p != '"') return NULL;
  jp->p++;
  Buf b;
  buf_init(&b);
  while (*jp->p && *jp->p != '"') {
    unsigned char ch = (unsigned char)*jp->p;
    if (ch < 0x20) {
      buf_free(&b);
      return NULL;
    }
    if (ch == '\\') {
      jp->p++;
      char esc = *jp->p;
      if (!esc) {
        buf_free(&b);
        return NULL;
      }
      jp->p++;
      switch (esc) {
        case '"': buf_putc(&b, '"'); break;
        case '\\': buf_putc(&b, '\\'); break;
        case '/': buf_putc(&b, '/'); break;
        case 'b': buf_putc(&b, '\b'); break;
        case 'f': buf_putc(&b, '\f'); break;
        case 'n': buf_putc(&b, '\n'); break;
        case 'r': buf_putc(&b, '\r'); break;
        case 't': buf_putc(&b, '\t'); break;
        case 'u': {
          uint32_t cp = 0;
          if (!parse_hex4(jp->p, &cp)) {
            buf_free(&b);
            return NULL;
          }
          jp->p += 4;
          if (cp >= 0xD800 && cp <= 0xDBFF && jp->p[0] == '\\' && jp->p[1] == 'u') {
            uint32_t low = 0;
            if (parse_hex4(jp->p + 2, &low) && low >= 0xDC00 && low <= 0xDFFF) {
              jp->p += 6;
              cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
            }
          }
          buf_put_utf8(&b, cp);
          break;
        }
        default:
          buf_free(&b);
          return NULL;
      }
    } else {
      buf_putc(&b, (char)ch);
      jp->p++;
    }
  }
  if (*jp->p != '"') {
    buf_free(&b);
    return NULL;
  }
  jp->p++;
  return buf_take(&b);
}

static JVal *jparse_val(JParser *jp);

static JVal *jparse_arr(JParser *jp) {
  jp->p++;
  jskip_ws(jp);
  JVal *v = jval_new(J_ARR);
  size_t cap = 0;
  if (*jp->p == ']') {
    jp->p++;
    return v;
  }
  for (;;) {
    JVal *item = jparse_val(jp);
    if (!item) {
      jval_free(v);
      return NULL;
    }
    if (v->u.arr.len == cap) {
      cap = cap ? cap * 2 : 8;
      v->u.arr.items = xrealloc(v->u.arr.items, cap * sizeof(JVal *));
    }
    v->u.arr.items[v->u.arr.len++] = item;
    jskip_ws(jp);
    if (*jp->p == ',') {
      jp->p++;
      jskip_ws(jp);
      continue;
    }
    if (*jp->p == ']') {
      jp->p++;
      return v;
    }
    jval_free(v);
    return NULL;
  }
}

static JVal *jparse_obj(JParser *jp) {
  jp->p++;
  jskip_ws(jp);
  JVal *v = jval_new(J_OBJ);
  size_t cap = 0;
  if (*jp->p == '}') {
    jp->p++;
    return v;
  }
  for (;;) {
    jskip_ws(jp);
    char *key = jparse_raw_str(jp);
    if (!key) {
      jval_free(v);
      return NULL;
    }
    jskip_ws(jp);
    if (*jp->p != ':') {
      free(key);
      jval_free(v);
      return NULL;
    }
    jp->p++;
    JVal *val = jparse_val(jp);
    if (!val) {
      free(key);
      jval_free(v);
      return NULL;
    }
    if (v->u.obj.len == cap) {
      cap = cap ? cap * 2 : 8;
      v->u.obj.entries = xrealloc(v->u.obj.entries, cap * sizeof(JKV));
    }
    v->u.obj.entries[v->u.obj.len].key = key;
    v->u.obj.entries[v->u.obj.len].val = val;
    v->u.obj.len++;
    jskip_ws(jp);
    if (*jp->p == ',') {
      jp->p++;
      continue;
    }
    if (*jp->p == '}') {
      jp->p++;
      return v;
    }
    jval_free(v);
    return NULL;
  }
}

static JVal *jparse_num(JParser *jp) {
  const char *start = jp->p;
  if (*jp->p == '-') jp->p++;
  if (*jp->p == '0') {
    jp->p++;
  } else if (*jp->p >= '1' && *jp->p <= '9') {
    while (isdigit((unsigned char)*jp->p)) jp->p++;
  } else {
    return NULL;
  }
  if (*jp->p == '.') {
    jp->p++;
    if (!isdigit((unsigned char)*jp->p)) return NULL;
    while (isdigit((unsigned char)*jp->p)) jp->p++;
  }
  if (*jp->p == 'e' || *jp->p == 'E') {
    jp->p++;
    if (*jp->p == '+' || *jp->p == '-') jp->p++;
    if (!isdigit((unsigned char)*jp->p)) return NULL;
    while (isdigit((unsigned char)*jp->p)) jp->p++;
  }
  JVal *v = jval_new(J_NUM);
  v->u.s = xstrdup_n(start, (size_t)(jp->p - start));
  return v;
}

static JVal *jparse_val(JParser *jp) {
  jskip_ws(jp);
  char c = *jp->p;
  if (!c) return NULL;
  if (c == '{') return jparse_obj(jp);
  if (c == '[') return jparse_arr(jp);
  if (c == '"') {
    char *s = jparse_raw_str(jp);
    if (!s) return NULL;
    JVal *v = jval_new(J_STR);
    v->u.s = s;
    return v;
  }
  if (strncmp(jp->p, "null", 4) == 0 && !isalnum((unsigned char)jp->p[4])) {
    jp->p += 4;
    return jval_new(J_NULL);
  }
  if (strncmp(jp->p, "true", 4) == 0 && !isalnum((unsigned char)jp->p[4])) {
    jp->p += 4;
    JVal *v = jval_new(J_BOOL);
    v->u.b = true;
    return v;
  }
  if (strncmp(jp->p, "false", 5) == 0 && !isalnum((unsigned char)jp->p[5])) {
    jp->p += 5;
    JVal *v = jval_new(J_BOOL);
    v->u.b = false;
    return v;
  }
  return jparse_num(jp);
}

static JVal *jparse(const char *text) {
  if (!text) return NULL;
  JParser jp = { text };
  JVal *v = jparse_val(&jp);
  if (!v) return NULL;
  jskip_ws(&jp);
  if (*jp.p != '\0') {
    jval_free(v);
    return NULL;
  }
  return v;
}

static const JVal *jobj_get(const JVal *obj, const char *key) {
  if (!obj || obj->type != J_OBJ) return NULL;
  for (size_t i = obj->u.obj.len; i > 0; i--) {
    if (strcmp(obj->u.obj.entries[i - 1].key, key) == 0) {
      return obj->u.obj.entries[i - 1].val;
    }
  }
  return NULL;
}

static const char *jobj_str(const JVal *obj, const char *key) {
  const JVal *v = jobj_get(obj, key);
  return (v && v->type == J_STR) ? v->u.s : NULL;
}

static void jwrite_str(Buf *b, const char *s) {
  buf_putc(b, '"');
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    unsigned char c = *p;
    switch (c) {
      case '"': buf_put(b, "\\\""); break;
      case '\\': buf_put(b, "\\\\"); break;
      case '\b': buf_put(b, "\\b"); break;
      case '\f': buf_put(b, "\\f"); break;
      case '\n': buf_put(b, "\\n"); break;
      case '\r': buf_put(b, "\\r"); break;
      case '\t': buf_put(b, "\\t"); break;
      default:
        if (c < 0x20) {
          buf_printf(b, "\\u%04x", c);
        } else {
          buf_putc(b, (char)c);
        }
        break;
    }
  }
  buf_putc(b, '"');
}

static void jwrite_val(Buf *b, const JVal *v) {
  if (!v) {
    buf_put(b, "null");
    return;
  }
  switch (v->type) {
    case J_NULL: buf_put(b, "null"); break;
    case J_BOOL: buf_put(b, v->u.b ? "true" : "false"); break;
    case J_NUM: buf_put(b, v->u.s); break;
    case J_STR: jwrite_str(b, v->u.s); break;
    case J_ARR:
      buf_putc(b, '[');
      for (size_t i = 0; i < v->u.arr.len; i++) {
        if (i) buf_putc(b, ',');
        jwrite_val(b, v->u.arr.items[i]);
      }
      buf_putc(b, ']');
      break;
    case J_OBJ:
      buf_putc(b, '{');
      for (size_t i = 0; i < v->u.obj.len; i++) {
        if (i) buf_putc(b, ',');
        jwrite_str(b, v->u.obj.entries[i].key);
        buf_putc(b, ':');
        jwrite_val(b, v->u.obj.entries[i].val);
      }
      buf_putc(b, '}');
      break;
  }
}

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
  for (;;) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    char *line = xstrdup_n(p, len);
    if (regexec(&re, line, 0, NULL, 0) == 0) {
      free(line);
      hit = true;
      break;
    }
    free(line);
    if (!nl) break;
    p = nl + 1;
  }
  regfree(&re);
  return hit;
}

static bool re_match_whole(const char *text, const char *pattern, int cflags, regmatch_t *pm, size_t nm) {
  regex_t re;
  if (regcomp(&re, pattern, REG_EXTENDED | cflags) != 0) return false;
  bool hit = regexec(&re, text, nm, pm, 0) == 0;
  regfree(&re);
  return hit;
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
  FILE *f = fopen(path, "rb");
  if (!f) return -1;
  char buf[32768];
  long lines = 0;
  for (;;) {
    size_t r = fread(buf, 1, sizeof(buf), f);
    for (size_t i = 0; i < r; i++) {
      if (buf[i] == '\n') lines++;
    }
    if (r < sizeof(buf)) break;
  }
  fclose(f);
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

static char *get_cwd_fallback(const JVal *root) {
  const char *cwd = jobj_str(root, "cwd");
  if (cwd && cwd[0]) return xstrdup(cwd);
  char buf[PATH_MAX];
  if (getcwd(buf, sizeof(buf))) return xstrdup(buf);
  return xstrdup(".");
}

static int run_shell_routing(void) {
  const char *route =
      "Run a command elsewhere with `z DIR && CMD` or the tool's own directory flag, "
      "such as `git -C DIR`. Copy with `fcp SRC DST`. Read a known path with the Read "
      "tool or `bat -pp -r A:B`. Find a file by name pattern with `fd`. Symbol and "
      "feature questions go to Search. Run Python with `uv run`. Fetch HTTP with "
      "`ax URL`. Change files with Edit or Write. shell-guard rewrites a leading cd, "
      "sed -n spans, cp, tsc --noEmit, and PIPESTATUS for you and blocks the rest.";
  Buf msg, out;
  buf_init(&msg);
  buf_init(&out);
  buf_put(&msg, "Shell routes for this session. They take precedence over the Bash advice in the system prompt: ");
  buf_put(&msg, route);
  buf_put(&out, "{\"hookSpecificOutput\":{\"hookEventName\":\"SessionStart\",\"additionalContext\":");
  jwrite_str(&out, msg.data);
  buf_put(&out, "}}\n");
  fwrite(out.data, 1, out.len, stdout);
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
    fprintf(stderr,
            "browser-file-guard: the built-in browser pane refuses most file:// pages "
            "(18 sessions hit \"couldn't open file://\"). To show a local HTML page, "
            "publish it with Artifact or send it with SendUserFile and display \"render\". "
            "For a visual check, run the skill's own checker (archify visual-check) or "
            "agent-browser on the file.\n");
    return 2;
  }
  return 0;
}

static int run_vesalius_language_guard(const JVal *root) {
  if (env_nonempty("VESALIUS_LANGUAGE_GUARD_OFF") || !root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  if (!ti || ti->type != J_OBJ) return 0;
  const char *target = jobj_str(ti, "target");
  if (!target) target = jobj_str(ti, "focus");
  if (!target) target = jobj_str(ti, "path");
  if (!target) return 0;
  const char *repo = jobj_str(root, "cwd");
  if (!repo || !repo[0]) repo = ".";
  size_t cut = strcspn(target, "#:");
  char *file = xstrdup_n(target, cut);
  if (re_match_line(file, "\\.(zig|rs|go|c|h|cc|cpp|py)$", REG_ICASE)) {
    fprintf(stderr,
            "vesalius-language-guard: vesalius resolves only TypeScript and Swift, so %s "
            "returns \"no declarations\". Outline it with 'codedb %s outline %s'. For a "
            "symbol use mcp__codedb__codedb_explain, for callers codedb_callpath, with "
            "project=%s.\n",
            file, repo, file, repo);
    free(file);
    return 2;
  }
  free(file);
  return 0;
}

static uint32_t posix_cksum(const unsigned char *data, size_t len) {
  static const uint32_t crctab[256] = {
    0x00000000u, 0x04c11db7u, 0x09823b6eu, 0x0d4326d9u, 0x130476dcu, 0x17c56b6bu, 0x1a864db2u, 0x1e475005u,
    0x2608edb8u, 0x22c9f00fu, 0x2f8ad6d6u, 0x2b4bcb61u, 0x350c9b64u, 0x31cd86d3u, 0x3c8ea00au, 0x384fbdbdu,
    0x4c11db70u, 0x48d0c6c7u, 0x4593e01eu, 0x4152fda9u, 0x5f15adacu, 0x5bd4b01bu, 0x569796c2u, 0x52568b75u,
    0x6a1936c8u, 0x6ed82b7fu, 0x639b0da6u, 0x675a1011u, 0x791d4014u, 0x7ddc5da3u, 0x709f7b7au, 0x745e66cdu,
    0x9823b6e0u, 0x9ce2ab57u, 0x91a18d8eu, 0x95609039u, 0x8b27c03cu, 0x8fe6dd8bu, 0x82a5fb52u, 0x8664e6e5u,
    0xbe2b5b58u, 0xbaea46efu, 0xb7a96036u, 0xb3687d81u, 0xad2f2d84u, 0xa9ee3033u, 0xa4ad16eau, 0xa06c0b5du,
    0xd4326d90u, 0xd0f37027u, 0xddb056feu, 0xd9714b49u, 0xc7361b4cu, 0xc3f706fbu, 0xceb42022u, 0xca753d95u,
    0xf23a8028u, 0xf6fb9d9fu, 0xfbb8bb46u, 0xff79a6f1u, 0xe13ef6f4u, 0xe5ffeb43u, 0xe8bccd9au, 0xec7dd02du,
    0x34867077u, 0x30476dc0u, 0x3d044b19u, 0x39c556aeu, 0x278206abu, 0x23431b1cu, 0x2e003dc5u, 0x2ac12072u,
    0x128e9dcfu, 0x164f8078u, 0x1b0ca6a1u, 0x1fcdbb16u, 0x018aeb13u, 0x054bf6a4u, 0x0808d07du, 0x0cc9cdcau,
    0x7897ab07u, 0x7c56b6b0u, 0x71159069u, 0x75d48ddeu, 0x6b93dddbu, 0x6f52c06cu, 0x6211e6b5u, 0x66d0fb02u,
    0x5e9f46bfu, 0x5a5e5b08u, 0x571d7dd1u, 0x53dc6066u, 0x4d9b3063u, 0x495a2dd4u, 0x44190b0du, 0x40d816bau,
    0xaca5c697u, 0xa864db20u, 0xa527fdf9u, 0xa1e6e04eu, 0xbfa1b04bu, 0xbb60adccu, 0xb6238b25u, 0xb2e29692u,
    0x8aad2b2fu, 0x8e6c3698u, 0x832f1041u, 0x87ee0df6u, 0x99a95df3u, 0x9d684044u, 0x902b669du, 0x94ea7b2au,
    0xe0b41de7u, 0xe4750050u, 0xe9362689u, 0xedf73b3eu, 0xf3b06b3bu, 0xf771768cu, 0xfa325055u, 0xfef34de2u,
    0xc6bcf05fu, 0xc27dede8u, 0xcf3ecb31u, 0xcbffd686u, 0xd5b88683u, 0xd1799b34u, 0xdc3abdedu, 0xd8fba05au,
    0x690ce0eeu, 0x6dcdfd59u, 0x608edb80u, 0x644fc637u, 0x7a089632u, 0x7ec98b85u, 0x738aad5cu, 0x774bb0ebu,
    0x4f040d56u, 0x4bc510e1u, 0x46863638u, 0x42472b8fu, 0x5c007b8au, 0x58c1663du, 0x558240e4u, 0x51435d53u,
    0x251d3b9eu, 0x21dc2629u, 0x2c9f00f0u, 0x285e1d47u, 0x36194d42u, 0x32d850f5u, 0x3f9b762cu, 0x3b5a6b9bu,
    0x0315d626u, 0x07d4cb91u, 0x0a97ed48u, 0x0e56f0ffu, 0x1011a0fau, 0x14d0bd4du, 0x19939b94u, 0x1d528623u,
    0xf12f560eu, 0xf5ee4bb9u, 0xf8ad6d60u, 0xfc6c70d7u, 0xe22b20d2u, 0xe6ea3d65u, 0xeba91bbcu, 0xef68060bu,
    0xd727bbb6u, 0xd3e6a601u, 0xdea580d8u, 0xda649d6fu, 0xc423cd6au, 0xc0e2d0ddu, 0xcda1f604u, 0xc960ebb3u,
    0xbd3e8d7eu, 0xb9ff90c9u, 0xb4bcb610u, 0xb07daba7u, 0xae3afba2u, 0xaafbe615u, 0xa7b8c0ccu, 0xa379dd7bu,
    0x9b3660c6u, 0x9ff77d71u, 0x92b45ba8u, 0x9675461fu, 0x8832161au, 0x8cf30badu, 0x81b02d74u, 0x857130c3u,
    0x5d8a9099u, 0x594b8d2eu, 0x5408abf7u, 0x50c9b640u, 0x4e8ee645u, 0x4a4ffbf2u, 0x470cdd2bu, 0x43cdc09cu,
    0x7b827d21u, 0x7f436096u, 0x7200464fu, 0x76c15bf8u, 0x68860bfdu, 0x6c47164au, 0x61043093u, 0x65c52d24u,
    0x119b4be9u, 0x155a565eu, 0x18197087u, 0x1cd86d30u, 0x029f3d35u, 0x065e2082u, 0x0b1d065bu, 0x0fdc1becu,
    0x3793a651u, 0x3352bbe6u, 0x3e119d3fu, 0x3ad08088u, 0x2497d08du, 0x2056cd3au, 0x2d15ebe3u, 0x29d4f654u,
    0xc5a92679u, 0xc1683bceu, 0xcc2b1d17u, 0xc8ea00a0u, 0xd6ad50a5u, 0xd26c4d12u, 0xdf2f6bcbu, 0xdbee767cu,
    0xe3a1cbc1u, 0xe760d676u, 0xea23f0afu, 0xeee2ed18u, 0xf0a5bd1du, 0xf464a0aau, 0xf9278673u, 0xfde69bc4u,
    0x89b8fd09u, 0x8d79e0beu, 0x803ac667u, 0x84fbdbd0u, 0x9abc8bd5u, 0x9e7d9662u, 0x933eb0bbu, 0x97ffad0cu,
    0xafb010b1u, 0xab710d06u, 0xa6322bdfu, 0xa2f33668u, 0xbcb4666du, 0xb8757bdau, 0xb5365d03u, 0xb1f740b4u
  };
  uint32_t crc = 0;
  for (size_t i = 0; i < len; i++) {
    crc = (crc << 8) ^ crctab[((crc >> 24) ^ data[i]) & 0xFFu];
  }
  for (size_t n = len; n > 0; n >>= 8) {
    crc = (crc << 8) ^ crctab[((crc >> 24) ^ (uint32_t)(n & 0xFFu)) & 0xFFu];
  }
  return ~crc;
}

static bool mkdir_p(const char *path) {
  char *copy = xstrdup(path);
  size_t len = strlen(copy);
  if (len > 1 && copy[len - 1] == '/') copy[len - 1] = '\0';
  for (char *p = copy + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
        free(copy);
        return false;
      }
      *p = '/';
    }
  }
  if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
    free(copy);
    return false;
  }
  free(copy);
  return true;
}

static int run_context_handoff(const JVal *root, const char *mode) {
  if (!root || !mode) return 0;
  const char *cwd = jobj_str(root, "cwd");
  if (!cwd || !cwd[0]) return 0;
  const char *sdir = getenv("CONTEXT_HANDOFF_DIR");
  Buf state_dir;
  buf_init(&state_dir);
  if (sdir && sdir[0]) {
    buf_put(&state_dir, sdir);
  } else {
    const char *xdg = getenv("XDG_STATE_HOME");
    if (xdg && xdg[0]) {
      buf_put(&state_dir, xdg);
    } else {
      const char *home = getenv("HOME");
      buf_printf(&state_dir, "%s/.local/state", home ? home : "");
    }
    buf_put(&state_dir, "/claude-handoff");
  }
  uint32_t crc = posix_cksum((const unsigned char *)cwd, strlen(cwd));
  Buf key_path;
  buf_init(&key_path);
  buf_printf(&key_path, "%s/%u", state_dir.data, crc);

  if (strcmp(mode, "save") == 0) {
    const char *t = jobj_str(root, "transcript_path");
    struct stat st;
    if (t && t[0] && stat(t, &st) == 0 && S_ISREG(st.st_mode)) {
      if (mkdir_p(state_dir.data)) {
        FILE *f = fopen(key_path.data, "w");
        if (f) {
          fprintf(f, "%s\n", t);
          fclose(f);
        }
      }
    }
  } else if (strcmp(mode, "resume") == 0) {
    const char *src = jobj_str(root, "source");
    char *transcript = NULL;
    Buf lead;
    buf_init(&lead);
    if (src && strcmp(src, "clear") == 0) {
      size_t tlen = 0;
      transcript = read_file_all(key_path.data, &tlen);
      if (transcript) {
        while (tlen > 0 && (transcript[tlen - 1] == '\n' || transcript[tlen - 1] == '\r')) {
          transcript[--tlen] = '\0';
        }
        buf_printf(&lead, "This session continues the previous session in this folder. Its full record is %s.", transcript);
      }
    } else if (src && strcmp(src, "compact") == 0) {
      const char *t = jobj_str(root, "transcript_path");
      if (t && t[0]) {
        transcript = xstrdup(t);
        buf_printf(&lead, "A summary replaced the earlier turns. The full record is still %s.", transcript);
      }
    }
    struct stat st;
    if (transcript && transcript[0] && stat(transcript, &st) == 0 && S_ISREG(st.st_mode)) {
      Buf ctx, out;
      buf_init(&ctx);
      buf_init(&out);
      buf_printf(
          &ctx,
          "%s\n\nThe record is JSONL, one event per line. It holds every user correction, decision, "
          "rejected approach, exact error string, and file path.\n\n"
          "1. Before the first task, read the user's earlier messages, since a correction there still binds:\n"
          "   jq -r 'select(.type==\"user\" and (.isMeta|not)) | .message.content | if type==\"string\" then . else (map(select(.type==\"text\").text) | join(\"\\n\")) end | select(length>0) | .[0:600]' %s | tail -n 60\n"
          "2. When the work or the user refers to something earlier, retrieve it before acting:\n"
          "   rg -o '.{0,300}TERM.{0,300}' %s | tail -n 20\n\n"
          "A hit is a receipt of a past event. Check live state (files, git, tests) before relying on it.",
          lead.data, transcript, transcript);
      buf_put(&out, "{\"hookSpecificOutput\":{\"hookEventName\":\"SessionStart\",\"additionalContext\":");
      jwrite_str(&out, ctx.data);
      buf_put(&out, "}}\n");
      fwrite(out.data, 1, out.len, stdout);
      buf_free(&ctx);
      buf_free(&out);
    }
    free(transcript);
    buf_free(&lead);
  }

  buf_free(&state_dir);
  buf_free(&key_path);
  return 0;
}

static bool has_subpath_arg(const char *s) {
  return re_match_line(s, "(^|[[:space:]])[^-[:space:]][^[:space:]]*/", 0);
}

static int run_search_guard_cmd(const char *cmd, const char *cwd, Buf *deny_out) {
  if (env_nonempty("SEARCH_GUARD_OFF") || !cmd || !cmd[0]) return 0;

  if (re_match_line(cmd, "(^|[;&|[:space:]])codedb([[:space:]]+[^[:space:]]+)?[[:space:]]+word[[:space:]]", 0) &&
      !re_match_line(cmd, "\\|[[:space:]]*(head|wc|tail|sort|uniq|awk|sed|rg|grep|cut)", 0)) {
    buf_put(deny_out,
            "search-guard: 'codedb word' has no result cap (1.7 MB for a common identifier). "
            "Use 'codedb <repo> explain SYM' (def + callers), 'codedb <repo> search --max-results 30 TEXT', "
            "or 'rg -c PAT <repo>' for counts; or pipe word to '| head -40'.");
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
      re_match_line(cmd, "(^|;|&&|\\|\\|)[[:space:]]*(rg|grep|egrep|fgrep)[[:space:]]", 0)) {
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
              "search-guard: rg/grep at the ~/devv umbrella root scans 65k files (19k in node_modules) "
              "in ~1.8 s and floods context. Scope to a repo dir: 'rg -c PAT <repo>/' then 'rg -n PAT <repo>/'.");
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

  if (re_match_line(cmd, "(^|[;&|[:space:]])(cat|bat)[[:space:]]", 0) &&
      !re_match_line(cmd, "--line-range|(^|[[:space:]])-r([[:space:]]|[0-9:])", 0)) {
    regex_t seg_re, tail_re, lead_re;
    regcomp(&seg_re, "(^|[[:space:]])(cat|bat)[[:space:]]+[^|;&]*(\\|[[:space:]]*[A-Za-z]+)?", REG_EXTENDED);
    regcomp(&tail_re, "\\|[[:space:]]*(head|tail|rg|grep|wc|jq|cut|awk|sort|uniq)$", REG_EXTENDED | REG_NOSUB);
    regcomp(&lead_re, "^[[:space:]]*(cat|bat)[[:space:]]+", REG_EXTENDED);
    long max_lines = parse_max_lines();
    int rc = 0;

    const char *p = cmd;
    for (;;) {
      const char *nl = strchr(p, '\n');
      size_t len = nl ? (size_t)(nl - p) : strlen(p);
      char *line = xstrdup_n(p, len);
      const char *lp = line;
      regmatch_t m[1];
      while (regexec(&seg_re, lp, 1, m, 0) == 0) {
        char *seg = xstrdup_n(lp + m[0].rm_so, (size_t)(m[0].rm_eo - m[0].rm_so));
        if (regexec(&tail_re, seg, 0, NULL, 0) != 0) {
          char *pipe_pos = strchr(seg, '|');
          if (pipe_pos) *pipe_pos = '\0';
          char *rest = seg;
          regmatch_t lm[1];
          if (regexec(&lead_re, seg, 1, lm, 0) == 0) rest = seg + lm[0].rm_eo;
          char *tok = rest;
          while (*tok) {
            while (*tok == ' ') tok++;
            if (!*tok) break;
            char *end = tok;
            while (*end && *end != ' ') end++;
            char *f = xstrdup_n(tok, (size_t)(end - tok));
            if (f[0] != '-') {
              Buf path;
              buf_init(&path);
              if (f[0] == '/') {
                buf_put(&path, f);
              } else {
                buf_printf(&path, "%s/%s", cwd ? cwd : ".", f);
              }
              long lines = count_file_lines(path.data);
              if (lines > max_lines) {
                buf_printf(deny_out,
                           "search-guard: %s has %ld lines. Read a span: 'bat -pp --line-range A:B %s' "
                           "after 'codedb <repo> outline %s', or the Read tool with offset/limit.",
                           f, lines, f, f);
                buf_free(&path);
                free(f);
                free(seg);
                free(line);
                rc = 2;
                goto done_search;
              }
              buf_free(&path);
            }
            free(f);
            tok = end;
          }
        }
        free(seg);
        if (m[0].rm_eo == 0) break;
        lp += m[0].rm_eo;
      }
      free(line);
      if (!nl) break;
      p = nl + 1;
    }

  done_search:
    regfree(&seg_re);
    regfree(&tail_re);
    regfree(&lead_re);
    if (rc) return rc;
  }

  return 0;
}

static void pr_deny(Buf *deny_out, const char *msg) {
  buf_printf(deny_out,
             "pr-body-guard: %s Load the `pr` skill (mattpocock-skills:pr), write the body "
             "to its template (## Summary, ## Evidence, ## Merge Danger) in a file, and pass "
             "that file with -F. PR_BODY_GUARD_OFF=1 skips this check.",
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
    buf_printf(&msg, "The PR body lacks%s.", missing.data);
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
  if (re_match_line(cmd, "(^|[;&|(])[[:space:]]*(jj[[:space:]]+pr|nix[[:space:]]+run[[:space:]]+[^;&|]*jj-pr)([[:space:]]|$)", 0)) {
    kind = "jj";
    if (re_match_line(cmd, "[[:space:]](-n|--dry-run|-h|--help)([[:space:]]|$)", 0)) return 0;
  } else if (re_match_line(cmd, "(^|[;&|(])[[:space:]]*gh[[:space:]]+pr[[:space:]]+(create|edit)([[:space:]]|$)", 0)) {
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
      pr_deny(deny_out, "gh pr create has no body file.");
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
    buf_printf(&msg, "Cannot resolve the body file path \"%s\". Pass an absolute path.", path);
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

  char *body = (access(path, R_OK) == 0) ? read_file_all(path, NULL) : NULL;
  if (!body) {
    Buf msg;
    buf_init(&msg);
    buf_printf(&msg, "Cannot read the body file \"%s\". Pass an absolute path to an existing file.", path);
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

static char *strip_heredocs(const char *cmd) {
  regex_t hd_re, term_prefix_re;
  regcomp(&hd_re, "<<-?[[:space:]]*[\"']?([A-Za-z_][A-Za-z0-9_]*)", REG_EXTENDED);
  regcomp(&term_prefix_re, "<<-?[[:space:]]*[\"']?", REG_EXTENDED);

  Buf out;
  buf_init(&out);
  bool in_heredoc = false;
  char *term = NULL;

  const char *p = cmd;
  for (;;) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    char *line = xstrdup_n(p, len);
    if (in_heredoc) {
      const char *t = line;
      while (*t == '\t') t++;
      if (term && strcmp(t, term) == 0) {
        in_heredoc = false;
        free(term);
        term = NULL;
      }
    } else {
      regmatch_t m[2];
      if (regexec(&hd_re, line, 2, m, 0) == 0) {
        free(term);
        term = xstrdup_n(line + m[1].rm_so, (size_t)(m[1].rm_eo - m[1].rm_so));
        in_heredoc = true;
      }
      buf_put(&out, line);
      buf_putc(&out, '\n');
    }
    free(line);
    if (!nl) break;
    p = nl + 1;
  }

  free(term);
  regfree(&hd_re);
  regfree(&term_prefix_re);
  return buf_take(&out);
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
        nest[++depth] = 'P';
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
      if (c == '$') nest[++depth] = 'P';
      buf_putc(&raw, '\n');
      i++;
    } else if (c == '|' || c == ';') {
      buf_putc(&raw, '\n');
    } else if (c == '(') {
      nest[++depth] = 'P';
      buf_putc(&raw, '\n');
    } else if (c == ')' && nest[depth] == 'P') {
      depth--;
      buf_putc(&raw, c);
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

  regex_t ws_re, pref_re;
  regcomp(&ws_re, "^[[:space:]]+", REG_EXTENDED);
  regcomp(&pref_re, "^((sudo|time|nohup|exec|command|env|xargs)[[:space:]]+|[A-Za-z_][A-Za-z0-9_]*=[^[:space:]]*[[:space:]]+)*", REG_EXTENDED);

  const char *p = raw.data ? raw.data : "";
  for (;;) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    const char *seg = p;
    size_t slen = len;
    while (slen > 0 && isspace((unsigned char)*seg)) {
      seg++;
      slen--;
    }
    char *line = xstrdup_n(seg, slen);
    regmatch_t m[1];
    const char *trimmed = line;
    if (regexec(&pref_re, line, 1, m, 0) == 0) {
      trimmed = line + m[0].rm_eo;
    }
    strlist_push(out, xstrdup(trimmed));
    free(line);
    if (!nl) break;
    p = nl + 1;
  }

  regfree(&ws_re);
  regfree(&pref_re);
  buf_free(&raw);
}

static bool seg_matches_any(const StrList *segs, const char *pat1, const char *pat2, const char *pat3) {
  regex_t r1, r2, r3;
  regcomp(&r1, pat1, REG_EXTENDED | REG_NOSUB);
  if (pat2) regcomp(&r2, pat2, REG_EXTENDED | REG_NOSUB);
  if (pat3) regcomp(&r3, pat3, REG_EXTENDED | REG_NOSUB);
  bool hit = false;
  for (size_t i = 0; i < segs->len; i++) {
    const char *s = segs->items[i];
    if (regexec(&r1, s, 0, NULL, 0) == 0 &&
        (!pat2 || regexec(&r2, s, 0, NULL, 0) == 0) &&
        (!pat3 || regexec(&r3, s, 0, NULL, 0) == 0)) {
      hit = true;
      break;
    }
  }
  regfree(&r1);
  if (pat2) regfree(&r2);
  if (pat3) regfree(&r3);
  return hit;
}

static void collect_write_targets(const StrList *segs, const char *filter_pat, bool require_heredoc, StrList *targets) {
  regex_t f_re, hd_re, devnull_re, tgt_re, pref_re;
  regcomp(&f_re, filter_pat, REG_EXTENDED | REG_NOSUB);
  if (require_heredoc) regcomp(&hd_re, "<<", REG_EXTENDED | REG_NOSUB);
  regcomp(&devnull_re, "[0-9]*>>?[[:space:]]*/dev/null", REG_EXTENDED);
  regcomp(&tgt_re, ">>?[[:space:]]*[^&[:space:]>;|]+|^tee[[:space:]]+(-a[[:space:]]+)?[^-[:space:]<]+", REG_EXTENDED);
  regcomp(&pref_re, "^(>>?|tee([[:space:]]+-a)?)[[:space:]]*", REG_EXTENDED);

  for (size_t i = 0; i < segs->len; i++) {
    const char *s = segs->items[i];
    if (regexec(&f_re, s, 0, NULL, 0) != 0) continue;
    if (require_heredoc && regexec(&hd_re, s, 0, NULL, 0) != 0) continue;

    Buf cleaned;
    buf_init(&cleaned);
    const char *cp = s;
    regmatch_t dm[1];
    while (regexec(&devnull_re, cp, 1, dm, 0) == 0) {
      buf_put_n(&cleaned, cp, (size_t)dm[0].rm_so);
      cp += dm[0].rm_eo;
      if (dm[0].rm_eo == 0) break;
    }
    buf_put(&cleaned, cp);

    const char *tp = cleaned.data ? cleaned.data : "";
    regmatch_t tm[1];
    while (regexec(&tgt_re, tp, 1, tm, 0) == 0) {
      char *tok = xstrdup_n(tp + tm[0].rm_so, (size_t)(tm[0].rm_eo - tm[0].rm_so));
      regmatch_t pm[1];
      const char *tval = tok;
      if (regexec(&pref_re, tok, 1, pm, 0) == 0) tval = tok + pm[0].rm_eo;
      strlist_push(targets, xstrdup(tval));
      free(tok);
      if (tm[0].rm_eo == 0) break;
      tp += tm[0].rm_eo;
    }
    buf_free(&cleaned);
  }

  regfree(&f_re);
  if (require_heredoc) regfree(&hd_re);
  regfree(&devnull_re);
  regfree(&tgt_re);
  regfree(&pref_re);
}

static bool writes_only_scratch(const StrList *targets, const char *cmd) {
  regex_t var_re, scratch_re;
  regcomp(&var_re, "^\\$\\{?([A-Za-z_][A-Za-z0-9_]*)\\}?(/.*)?$", REG_EXTENDED);
  regcomp(&scratch_re, "^(/private)?/tmp/claude-[0-9]+/|/scratchpad(/|$)", REG_EXTENDED | REG_NOSUB);
  bool found = false;
  bool ok = true;

  for (size_t i = 0; i < targets->len; i++) {
    char *target = strip_outer_quotes(targets->items[i]);
    regmatch_t vm[3];
    if (regexec(&var_re, target, 3, vm, 0) == 0) {
      char *vname = xstrdup_n(target + vm[1].rm_so, (size_t)(vm[1].rm_eo - vm[1].rm_so));
      char *rest = (vm[2].rm_so >= 0) ? xstrdup_n(target + vm[2].rm_so, (size_t)(vm[2].rm_eo - vm[2].rm_so)) : xstrdup("");
      Buf assign_pat;
      buf_init(&assign_pat);
      buf_printf(&assign_pat, "(^|[[:space:];&])%s=([^[:space:];&]+)", vname);
      regmatch_t am[3];
      bool resolved = re_match_whole(cmd, assign_pat.data, 0, am, 3);
      buf_free(&assign_pat);
      free(vname);
      if (!resolved) {
        free(rest);
        free(target);
        ok = false;
        break;
      }
      char *raw_val = xstrdup_n(cmd + am[2].rm_so, (size_t)(am[2].rm_eo - am[2].rm_so));
      char *val = strip_outer_quotes(raw_val);
      free(raw_val);
      Buf combined;
      buf_init(&combined);
      buf_printf(&combined, "%s%s", val, rest);
      free(val);
      free(rest);
      free(target);
      target = buf_take(&combined);
    }
    if (strstr(target, "..") != NULL || regexec(&scratch_re, target, 0, NULL, 0) != 0) {
      free(target);
      ok = false;
      break;
    }
    free(target);
    found = true;
  }

  regfree(&var_re);
  regfree(&scratch_re);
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
  while (*rest && isspace((unsigned char)*rest)) rest++;
  if (rest[0] == '|' && rest[1] != '|') return false;
  if (strchr(seg, '>') != NULL || strchr(seg, '<') != NULL) return false;

  StrList args;
  strlist_init(&args);
  split_words_ws(seg, &args);
  bool found = false;
  const char *home = getenv("HOME");

  for (size_t i = 1; i < args.len; i++) {
    const char *arg = args.items[i];
    if (strncmp(arg, "-r", 2) == 0 || strncmp(arg, "--line-range", 12) == 0) {
      found = false;
      break;
    }
    if (arg[0] == '-') continue;
    char *f = strip_outer_quotes(arg);
    if (strchr(f, '$') || strchr(f, '*') || strchr(f, '?') || strchr(f, '`')) {
      free(f);
      continue;
    }
    Buf path;
    buf_init(&path);
    if (strncmp(f, "~/", 2) == 0) {
      buf_printf(&path, "%s/%s", home ? home : "", f + 2);
    } else if (f[0] == '/') {
      buf_put(&path, f);
    } else {
      buf_printf(&path, "%s/%s", work_dir ? work_dir : "", f);
    }
    free(f);
    long n = count_file_lines(path.data);
    buf_free(&path);
    if (n > 300) {
      *long_file = xstrdup(arg);
      *long_lines = n;
      found = true;
      break;
    }
  }
  strlist_free(&args);
  return found;
}

static bool match_exact_re(const char *s, const char *pat) {
  regex_t re;
  if (regcomp(&re, pat, REG_EXTENDED | REG_NOSUB) != 0) return false;
  bool ok = regexec(&re, s, 0, NULL, 0) == 0;
  regfree(&re);
  return ok;
}

static const char *shell_basename(void) {
  const char *sh = getenv("SHELL");
  if (!sh || !sh[0]) return "";
  const char *sl = strrchr(sh, '/');
  return sl ? sl + 1 : sh;
}

static bool is_python_or_env_mgr(const char *w) {
  return match_exact_re(
      w,
      "^(python|python[23]|python[23]\\.[0-9]+.*|.*/python|.*/python[23]|.*/python[23]\\.[0-9]+.*|pip|pip3|pip3\\.[0-9]+.*|virtualenv|pipenv|poetry)$");
}

static char *replace_span(const char *s, regoff_t so, regoff_t eo, const char *repl) {
  Buf b;
  buf_init(&b);
  buf_put_n(&b, s, (size_t)so);
  buf_put(&b, repl);
  buf_put(&b, s + eo);
  return buf_take(&b);
}

static int run_shell_guard_core(const JVal *root, const char *orig_cmd, Buf *deny_out, char **rewritten_cmd, Buf *rewrite_json) {
  if (!orig_cmd || !orig_cmd[0]) return 0;
  char *cmd = xstrdup(orig_cmd);
  StrList rewrites;
  strlist_init(&rewrites);

  const char *hook_evt = root ? jobj_str(root, "hook_event_name") : NULL;
  const char *sh_base = shell_basename();
  bool is_zsh = (strcmp(sh_base, "zsh") == 0);
  bool tool_off = env_nonempty("TOOL_GUARD_OFF");

  if (hook_evt && strcmp(hook_evt, "PreToolUse") == 0 && !tool_off && strstr(cmd, "<<") == NULL) {
    regmatch_t m[8];
    if (re_match_whole(cmd, "^cd[[:space:]]+[^[:space:];&|]+[[:space:]]*(&&|;)", 0, m, 2)) {
      char *next = xmalloc(strlen(cmd));
      next[0] = 'z';
      strcpy(next + 1, cmd + 2);
      free(cmd);
      cmd = next;
      strlist_push_unique(&rewrites, "cd DIR -> z DIR");
    }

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

    if (strstr(cmd, "/nix/store") == NULL) {
      regex_t cp_re;
      regcomp(&cp_re, "(^|[;&|][[:space:]]*)cp([[:space:]]+-[rRpa]+)*[[:space:]]+([^-[:space:]])", REG_EXTENDED);
      while (regexec(&cp_re, cmd, 4, m, 0) == 0) {
        Buf r;
        buf_init(&r);
        buf_put_n(&r, cmd + m[1].rm_so, (size_t)(m[1].rm_eo - m[1].rm_so));
        buf_put(&r, "fcp ");
        buf_put_n(&r, cmd + m[3].rm_so, (size_t)(m[3].rm_eo - m[3].rm_so));
        char *next = replace_span(cmd, m[0].rm_so, m[0].rm_eo, r.data);
        buf_free(&r);
        free(cmd);
        cmd = next;
        strlist_push_unique(&rewrites, "cp [-rRpa] -> fcp");
      }
      regfree(&cp_re);
    }

    regex_t tsc_re;
    regcomp(&tsc_re,
            "(^|[;&|][[:space:]]*)((bunx|npx|pnpx|bun[[:space:]]+x)[[:space:]]+(--bun[[:space:]]+)?)?tsc(([[:space:]]+(--noEmit|-p[[:space:]]+[^-[:space:];&|][^[:space:];&|]*|--project[[:space:]]+[^-[:space:];&|][^[:space:];&|]*|--(no[A-Z]|strict|exactOptional)[A-Za-z]*))+)",
            REG_EXTENDED);
    while (regexec(&tsc_re, cmd, 6, m, 0) == 0) {
      char *flags = xstrdup_n(cmd + m[5].rm_so, (size_t)(m[5].rm_eo - m[5].rm_so));
      if (strstr(flags, "--noEmit") == NULL) {
        free(flags);
        break;
      }
      char *stripped = str_replace_all(flags, "--noEmit", "");
      free(flags);
      Buf sq;
      buf_init(&sq);
      bool in_ws = false;
      for (const char *sp = stripped; *sp; sp++) {
        if (isspace((unsigned char)*sp)) {
          if (!in_ws) {
            buf_putc(&sq, ' ');
            in_ws = true;
          }
        } else {
          buf_putc(&sq, *sp);
          in_ws = false;
        }
      }
      free(stripped);
      Buf r;
      buf_init(&r);
      buf_put_n(&r, cmd + m[1].rm_so, (size_t)(m[1].rm_eo - m[1].rm_so));
      buf_put(&r, "bun check --no-script");
      if (sq.data) buf_put(&r, sq.data);
      buf_free(&sq);
      char *next = replace_span(cmd, m[0].rm_so, m[0].rm_eo, r.data);
      buf_free(&r);
      free(cmd);
      cmd = next;
      strlist_push_unique(&rewrites, "tsc --noEmit -> bun check --no-script");
    }
    regfree(&tsc_re);

    if (is_zsh) {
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

  int rc = 0;

  if (!env_nonempty("EDIT_GUARD_OFF")) {
    if (re_match_line(cmd, "<<|[[:space:]]-c[[:space:]]|[[:space:]]-e[[:space:]]", 0) &&
        re_match_line(cmd, "open\\([^)]*,[[:space:]]*(mode[[:space:]]*=[[:space:]]*)?['\"][wax]|write_text\\(|writelines\\(|\\.write\\(|writeFile", 0)) {
      buf_put(deny_out,
              "shell-guard: change a file with the Edit tool (exact old_string -> new_string; "
              "it fails loudly on a missed anchor, replace_all for every occurrence). Create a "
              "file with the Write tool. Inline scripts that call open(...,'w') or .write() are denied.");
      rc = 2;
      goto done;
    }
    if (re_match_line(cmd_no_hd, "(^|[;&|(`[:space:]])sed[[:space:]]+(-[a-zA-Z]*i|--in-place)", 0)) {
      buf_put(deny_out,
              "shell-guard: in-place sed is denied (16-38% error rate in your transcripts). "
              "Use the Edit tool: old_string -> new_string, replace_all: true for every occurrence.");
      rc = 2;
      goto done;
    }
    if (seg_matches_any(&segs_blank, "^(perl|ruby)([[:space:]]+-[^[:space:]]*)*[[:space:]]+-[0-9a-zA-Z]*i", NULL, NULL)) {
      buf_put(deny_out,
              "shell-guard: in-place perl or ruby is denied. It exits 0 when the pattern matches "
              "nothing, so a missed edit looks done. Use the Edit tool: old_string -> new_string, "
              "replace_all: true for every occurrence. A rule across files: 'sg -p PAT -r REPL --lang X DIR' then -U.");
      rc = 2;
      goto done;
    }
    if (strstr(cmd, "<<") != NULL) {
      regex_t devnull_re;
      regcomp(&devnull_re, "[0-9]*>>?[[:space:]]*/dev/null", REG_EXTENDED);
      regex_t cat_re, hd_re, redir_re;
      regcomp(&cat_re, "^(cat|tee)([[:space:]]|$)", REG_EXTENDED | REG_NOSUB);
      regcomp(&hd_re, "<<", REG_EXTENDED | REG_NOSUB);
      regcomp(&redir_re, "(>>?[[:space:]]*[^&[:space:]>]|^tee[[:space:]]+(-a[[:space:]]+)?[^-[:space:]<])", REG_EXTENDED | REG_NOSUB);
      bool has_hd_write = false;
      for (size_t i = 0; i < segs_blank.len; i++) {
        const char *s = segs_blank.items[i];
        if (regexec(&cat_re, s, 0, NULL, 0) != 0 || regexec(&hd_re, s, 0, NULL, 0) != 0) continue;
        Buf cl;
        buf_init(&cl);
        const char *cp = s;
        regmatch_t dm[1];
        while (regexec(&devnull_re, cp, 1, dm, 0) == 0) {
          buf_put_n(&cl, cp, (size_t)dm[0].rm_so);
          cp += dm[0].rm_eo;
          if (dm[0].rm_eo == 0) break;
        }
        buf_put(&cl, cp);
        if (cl.data && regexec(&redir_re, cl.data, 0, NULL, 0) == 0) has_hd_write = true;
        buf_free(&cl);
        if (has_hd_write) break;
      }
      regfree(&devnull_re);
      regfree(&cat_re);
      regfree(&hd_re);
      regfree(&redir_re);

      if (has_hd_write) {
        StrList tgts;
        strlist_init(&tgts);
        collect_write_targets(&segs, "^(cat|tee)([[:space:]]|$)", true, &tgts);
        bool scratch_ok = writes_only_scratch(&tgts, cmd);
        strlist_free(&tgts);
        if (!scratch_ok) {
          buf_put(deny_out,
                  "shell-guard: create the file with the Write tool (content lands verbatim, "
                  "no heredoc quoting). Change lines with the Edit tool. A heredoc redirected "
                  "into a file is denied.");
          rc = 2;
          goto done;
        }
      }
    }
    if (seg_matches_any(&segs_blank, "(^|[&[:space:]])(echo|printf)[[:space:]][^&]*>>?[[:space:]]*([^&[:space:]>/]|/(Users|home|private|tmp|var|opt|etc)/)", NULL, NULL)) {
      StrList tgts;
      strlist_init(&tgts);
      collect_write_targets(&segs, "(^|[&[:space:]])(echo|printf)[[:space:]]", false, &tgts);
      bool scratch_ok = writes_only_scratch(&tgts, cmd);
      strlist_free(&tgts);
      if (!scratch_ok) {
        buf_put(deny_out,
                "shell-guard: append with the Edit tool (old_string = the current last line, "
                "new_string = that line plus the addition) or create the file with the Write "
                "tool. echo/printf into a file is denied.");
        rc = 2;
        goto done;
      }
    }
  }

  char *work_dir = get_cwd_fallback(root);
  bool uv_off = env_nonempty("UV_GUARD_OFF");
  bool jj_off = env_nonempty("JJ_GUARD_OFF");
  const char *home = getenv("HOME");
  const char *jj_pr_route =
      "shell-guard: this is a jj workspace, and PRs go through jj pr so the bookmark, push, "
      "and PR stay in step. Open or update: 'jj pr NAME -m MSG -F BODY' (write BODY with the "
      "pr skill). Land: add '--land', or '--land --wait' to gate on CI. Stack: 'jj pr' per "
      "layer, then 'gh stack link A B C'. Reading PRs (gh pr view, gh pr checks, "
      "better-github-skill scripts) stays allowed. The jj skill has the rest.";

  for (size_t i = 0; i < segs.len; i++) {
    const char *seg = segs.items[i];
    size_t fw_len = strcspn(seg, " \t\n\r");
    char *fw = xstrdup_n(seg, fw_len);

    if (!uv_off && is_python_or_env_mgr(fw)) {
      buf_put(deny_out,
              "shell-guard: Python runs through uv. Script: 'uv run script.py' (deps in "
              "'# /// script' metadata). Stdin: uv run - <<'PY'. One-liner: uv run python -c "
              "'...'. Extra dep: 'uv run --with PKG ...'. Install: 'uv add PKG' (project) or "
              "'uv pip install PKG'. A .venv project: 'uv run python ...' uses that .venv. A "
              "poetry project: convert it with 'uvx migrate-to-uv', then use 'uv run'. Tools: "
              "'uvx ty check', 'ruff check --fix . && ruff format .'.");
      free(fw);
      free(work_dir);
      rc = 2;
      goto done;
    }

    if (!tool_off) {
      if ((strcmp(fw, "sed") == 0) && !sed_reads_stdin(seg)) {
        buf_put(deny_out,
                "shell-guard: sed on a file is denied. A span: 'bat -pp -r A:B FILE'. A file "
                "change: the Edit tool. sed in a pipe ('CMD | sed s/A/B/') is allowed.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (strcmp(fw, "sd") == 0) {
        buf_put(deny_out,
                "shell-guard: sd is not installed. A file change: the Edit tool, replace_all: "
                "true for every occurrence. A stream rewrite: 'CMD | sed s/A/B/'. A rule across "
                "files: 'sg -p PAT -r REPL --lang X DIR' then -U.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (strcmp(fw, "find") == 0) {
        buf_put(deny_out,
                "shell-guard: find is denied. Use 'fd PATTERN [DIR]' (-e EXT, -t f|d, -H for "
                "hidden, -i for -iname, -d N for -maxdepth, -E GLOB for -not -path).");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (strcmp(fw, "awk") == 0 && match_exact_re(seg, "^awk[[:space:]]-i.*")) {
        buf_put(deny_out,
                "shell-guard: in-place awk is denied. A file change: the Edit tool; a rule "
                "across files: 'sg -p PAT -r REPL --lang X DIR' then -U.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (strcmp(fw, "cd") == 0) {
        buf_put(deny_out,
                "shell-guard: use 'z DIR && CMD' instead of cd. DIR is a path or a zoxide name. "
                "A tool's own directory flag also works: 'git -C DIR', 'make -C DIR', 'rg PAT DIR'.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (strcmp(fw, "cp") == 0) {
        buf_put(deny_out,
                "shell-guard: cp is denied. Use 'fcp SRC DST' or 'fcp SRC... DIR'. fcp takes no "
                "flags: it copies directories recursively and keeps file modes, so drop -r, -R, "
                "-p, and -a. A read-only source such as /nix/store gives read-only directories, "
                "so fcp fails inside them. Copy that tree with 'tar -C SRC -cf - . | tar -C DST "
                "-xf -', then 'chmod -R u+w DST'.");
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (strcmp(fw, "curl") == 0 && strstr(cmd, "AX_FAILED=1 curl") == NULL) {
        buf_put(deny_out,
                "shell-guard: fetch HTTP with 'ax URL'. Its report has status, ms, headers, and "
                "a parsed JSON body, so drop -s, -o /dev/null, and -w '%{http_code} %{time_total}'. "
                "Flags carry over: -X, -H, -d, -u, -I, -o FILE, -k, -m SECS, -f. Body only: "
                "'ax URL --body | jq ...'. Keep -m under the 10 s Bash timeout, or pass the Bash "
                "tool's timeout. After ax fails or lacks a feature, run 'AX_FAILED=1 curl ...' "
                "and name the ax failure.");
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
                     "shell-guard: %s has %ld lines, and a whole-file read was 19%% of Bash output "
                     "in past sessions. Read a span: 'bat -pp -r A:B %s', or the Read tool with "
                     "offset and limit. Find the span first with 'rg -n PAT %s'. A pipe ('cat FILE "
                     "| head') or a file of 300 lines or fewer is allowed.",
                     lf, ll, lf, lf);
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
      if (match_exact_re(jfw, "^(tsc|.*/tsc|vue-tsc|.*/vue-tsc)$")) {
        buf_put(deny_out,
                "shell-guard: tsc is denied. Type-check with 'bun check -b'. It follows tsconfig "
                "references like 'tsc -b' and reports the same errors. One project: 'bun check -p "
                "DIR'. A file and its imports: 'bun check FILE'. A repo with a typecheck script: "
                "'bun run typecheck'.");
        free(jfw);
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (match_exact_re(jfw, "^(eslint|.*/eslint|oxlint|.*/oxlint)$")) {
        buf_put(deny_out,
                "shell-guard: eslint and oxlint are denied. Lint with 'bun lint --type-aware', "
                "and add --fix to apply fixes. A repo with a lint script: 'bun run lint'.");
        free(jfw);
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      if (match_exact_re(jfw, "^(prettier|.*/prettier|oxfmt|.*/oxfmt)$")) {
        buf_put(deny_out,
                "shell-guard: prettier and oxfmt are denied. Format with 'bun fmt', or check "
                "with 'bun fmt --check'. A repo with a format script: 'bun run format' or 'bun "
                "run format:check'.");
        free(jfw);
        free(fw);
        free(work_dir);
        rc = 2;
        goto done;
      }
      free(jfw);
    }

    free(fw);
    if (jj_off) continue;

    StrList words;
    strlist_init(&words);
    split_words_ws(seg, &words);
    if (words.len == 0) {
      strlist_free(&words);
      continue;
    }
    const char *w0 = words.items[0];
    if (strcmp(w0, "cd") == 0) {
      const char *arg = (words.len > 1) ? words.items[1] : (home ? home : "");
      char *nw = resolve_dir(work_dir, arg);
      free(work_dir);
      work_dir = nw;
    } else if (strcmp(w0, "z") == 0) {
      if (words.len == 1) {
        free(work_dir);
        work_dir = xstrdup(home ? home : "");
      } else if (words.len == 2 && strcmp(words.items[1], "-") == 0) {
        free(work_dir);
        work_dir = xstrdup("");
      } else if (words.len == 2) {
        char *zd = resolve_dir(work_dir, words.items[1]);
        if (!zd[0]) {
          free(zd);
          zd = query_zoxide(work_dir, &words.items[1], 1);
        }
        free(work_dir);
        work_dir = zd;
      } else {
        char *zd = query_zoxide(work_dir, &words.items[1], words.len - 1);
        free(work_dir);
        work_dir = zd;
      }
    } else if (strcmp(w0, "git") == 0) {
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
      if (match_exact_re(sub, "^(add|commit|checkout|switch|stash|reset|restore|rebase|merge|cherry-pick|revert|pull|am|rm|mv)$")) {
        if (in_jj_workspace(git_dir)) {
          buf_printf(deny_out,
                     "shell-guard: '%s' is a jj workspace, and 'git %s' desyncs jj's working copy. "
                     "Use jj: add -> nothing (jj tracks every file); commit -> 'jj commit -m MSG'; "
                     "checkout/switch -> 'jj new REV' or 'jj edit REV'; stash -> 'jj new @-'; "
                     "reset/restore -> 'jj restore'; rebase -> 'jj rebase'; merge -> 'jj new A B'; "
                     "pull -> 'jj git fetch'. Read-only git (log, show, diff, blame) stays allowed. "
                     "The jj skill has the rest.",
                     git_dir, sub);
          free(git_dir);
          strlist_free(&words);
          free(work_dir);
          rc = 2;
          goto done;
        }
      } else if (strcmp(sub, "worktree") == 0) {
        const char *sub2 = (wi + 1 < words.len) ? words.items[wi + 1] : "";
        if (strcmp(sub2, "add") == 0 && in_jj_workspace(git_dir)) {
          buf_printf(deny_out,
                     "shell-guard: '%s' is a jj workspace, and a Git worktree is a checkout jj "
                     "does not track. Run 'jj workspace add --name NAME -r REV ../REPO.NAME'. "
                     "Bring a checkout's commits back under @ with 'agent-checkout land NAME'.",
                     git_dir);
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
    }
    strlist_free(&words);
  }
  free(work_dir);

  if (!tool_off && is_zsh) {
    regex_t sq_re;
    regcomp(&sq_re, "'[^']*'", REG_EXTENDED);
    Buf no_sq;
    buf_init(&no_sq);
    const char *sp = cmd_no_hd;
    regmatch_t sm[1];
    while (regexec(&sq_re, sp, 1, sm, 0) == 0) {
      buf_put_n(&no_sq, sp, (size_t)sm[0].rm_so);
      sp += sm[0].rm_eo;
      if (sm[0].rm_eo == 0) break;
    }
    buf_put(&no_sq, sp);
    regfree(&sq_re);
    if (no_sq.data && re_match_line(no_sq.data, "\\$\\{?PIPESTATUS", 0)) {
      buf_free(&no_sq);
      buf_put(deny_out,
              "shell-guard: the Bash tool runs zsh, where PIPESTATUS is unset. Use "
              "${pipestatus[1]} for the first command's status (zsh counts from 1), or drop the "
              "pipe and read $?.");
      rc = 2;
      goto done;
    }
    buf_free(&no_sq);
  }

  if (strcmp(cmd, orig_cmd) != 0) {
    if (rewritten_cmd) *rewritten_cmd = xstrdup(cmd);
    if (rewrite_json) {
      Buf why, ctx;
      buf_init(&why);
      buf_init(&ctx);
      for (size_t i = 0; i < rewrites.len; i++) {
        if (i) buf_put(&why, ", ");
        buf_put(&why, rewrites.items[i]);
      }
      buf_printf(&ctx, "shell-guard rewrote this command (%s) and ran: %s",
                 why.data ? why.data : "", cmd);
      buf_put(rewrite_json, "{\"hookSpecificOutput\":{\"hookEventName\":\"PreToolUse\",\"updatedInput\":");
      jwrite_obj_with_command(rewrite_json, root ? jobj_get(root, "tool_input") : NULL, cmd);
      buf_put(rewrite_json, ",\"additionalContext\":");
      jwrite_str(rewrite_json, ctx.data);
      buf_put(rewrite_json, "}}\n");
      buf_free(&why);
      buf_free(&ctx);
    }
  }

done:
  free(cmd);
  free(cmd_no_hd);
  strlist_free(&segs);
  strlist_free(&segs_blank);
  strlist_free(&rewrites);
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
  int rc = run_search_guard_cmd(cmd, cwd, &deny);
  if (rc == 2 && deny.len > 0) fprintf(stderr, "%s\n", deny.data);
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
  if (rc == 2 && deny.len > 0) fprintf(stderr, "%s\n", deny.data);
  buf_free(&deny);
  free(cwd);
  return rc;
}

static int run_shell_guard(const JVal *root) {
  if (!root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  const char *cmd = jobj_str(ti, "command");
  if (!cmd || !cmd[0]) return 0;
  Buf deny, rjson;
  buf_init(&deny);
  buf_init(&rjson);
  int rc = run_shell_guard_core(root, cmd, &deny, NULL, &rjson);
  if (rc == 2 && deny.len > 0) {
    fprintf(stderr, "%s\n", deny.data);
  } else if (rc == 0 && rjson.len > 0) {
    fwrite(rjson.data, 1, rjson.len, stdout);
  }
  buf_free(&deny);
  buf_free(&rjson);
  return rc;
}

static int run_pre_bash(const JVal *root) {
  if (!root) return 0;
  const JVal *ti = jobj_get(root, "tool_input");
  const char *cmd = jobj_str(ti, "command");
  if (!cmd || !cmd[0]) return 0;
  char *cwd = get_cwd_fallback(root);
  Buf deny, rjson;
  buf_init(&deny);
  buf_init(&rjson);
  char *rewritten = NULL;

  int rc = run_search_guard_cmd(cmd, cwd, &deny);
  if (rc == 0) rc = run_shell_guard_core(root, cmd, &deny, &rewritten, &rjson);
  if (rc == 0) rc = run_pr_body_guard_cmd(rewritten ? rewritten : cmd, cwd, &deny);

  if (rc == 2 && deny.len > 0) {
    fprintf(stderr, "%s\n", deny.data);
  } else if (rc == 0 && rjson.len > 0) {
    fwrite(rjson.data, 1, rjson.len, stdout);
  }
  free(rewritten);
  buf_free(&deny);
  buf_free(&rjson);
  free(cwd);
  return rc;
}

static int agy_allow(void) {
  printf("{\"decision\":\"allow\"}\n");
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
  fwrite(out.data, 1, out.len, stdout);
  buf_free(&out);
  free(s4);
}

static bool arg_is_present(const JVal *args, const char *key) {
  const JVal *v = jobj_get(args, key);
  if (!v || v->type == J_NULL) return false;
  if (v->type == J_STR) return v->u.s[0] != '\0';
  return true;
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
      Buf gp, jp;
      buf_init(&gp);
      buf_init(&jp);
      buf_printf(&gp, "%s/.git", cwd);
      buf_printf(&jp, "%s/.jj", cwd);
      struct stat st;
      if ((lstat(gp.data, &st) == 0 || lstat(jp.data, &st) == 0) && has_codedb_status_not_indexed(cwd)) {
        spawn_codedb_reindex(cwd);
      }
      buf_free(&gp);
      buf_free(&jp);
    }
    printf("{}\n");
    return 0;
  }

  const char *tool = jobj_str(tc, "name");
  if (!tool) return agy_allow();

  if (strcmp(tool, "read_file") == 0) {
    if (env_nonempty("SEARCH_GUARD_OFF")) return agy_allow();
    if (arg_is_present(targs, "StartLine") || arg_is_present(targs, "EndLine") || arg_is_present(targs, "ByteOffset")) {
      return agy_allow();
    }
    const char *target = jobj_str(targs, "Path");
    if (!target || !target[0] || !has_agy_read_ext(target)) return agy_allow();
    long lines = count_file_lines(target);
    if (lines > parse_max_lines()) {
      const char *repo = cwd[0] ? cwd : ".";
      char *dir_dup = NULL;
      if (!cwd[0]) {
        dir_dup = xstrdup(target);
        char *sl = strrchr(dir_dup, '/');
        if (sl) {
          *sl = '\0';
          repo = dir_dup[0] ? dir_dup : "/";
        } else {
          repo = ".";
        }
      }
      Buf msg, out;
      buf_init(&msg);
      buf_init(&out);
      buf_printf(&msg,
                 "search-guard: %s has %ld lines. Inspect its symbols first with 'codedb %s "
                 "outline %s' or 'vesalius outline %s', then call read_file with StartLine and EndLine.",
                 target, lines, repo, target, target);
      buf_put(&out, "{\"decision\":\"deny\",\"reason\":");
      jwrite_str(&out, msg.data);
      buf_put(&out, "}\n");
      fwrite(out.data, 1, out.len, stdout);
      buf_free(&msg);
      buf_free(&out);
      free(dir_dup);
      return 0;
    }
    return agy_allow();
  }

  if (strcmp(tool, "run_command") != 0) return agy_allow();
  const char *cmd = jobj_str(targs, "CommandLine");
  if (!cmd || !cmd[0]) return agy_allow();

  if (re_match_line(cmd, "(^|[;&|(]|&&|\\|\\|)[[:space:]]*(btm|top|htop|less|more|watch|vi|vim|nvim)([[:space:]]|$)", 0)) {
    agy_deny("Full-screen programs wait for a key that never comes here. Use a one-shot command instead: procs --sortd cpu | head -n 20 for processes, bat -pp -r A:B FILE to read a file.");
    return 0;
  }

  const char *default_guards[2] = { "search-guard", "shell-guard" };
  const char *const *guards = (argc > 0) ? (const char *const *)argv : default_guards;
  int n_guards = (argc > 0) ? argc : 2;

  Buf claude_payload;
  buf_init(&claude_payload);
  buf_put(&claude_payload, "{\"tool_name\":\"Bash\",\"tool_input\":{\"command\":");
  jwrite_str(&claude_payload, cmd);
  buf_put(&claude_payload, "},\"cwd\":");
  jwrite_str(&claude_payload, cwd);
  buf_put(&claude_payload, "}");
  JVal *croot = jparse(claude_payload.data);

  for (int i = 0; i < n_guards; i++) {
    const char *g = guards[i];
    const char *base = strrchr(g, '/');
    base = base ? base + 1 : g;
    Buf reason;
    buf_init(&reason);
    int grc = 0;
    if (strcmp(base, "search-guard") == 0 || strcmp(base, "search-guard.sh") == 0) {
      grc = run_search_guard_cmd(cmd, cwd[0] ? cwd : ".", &reason);
    } else if (strcmp(base, "shell-guard") == 0 || strcmp(base, "shell-guard.sh") == 0) {
      grc = run_shell_guard_core(croot, cmd, &reason, NULL, NULL);
    } else if (strcmp(base, "pr-body-guard") == 0 || strcmp(base, "pr-body-guard.sh") == 0) {
      grc = run_pr_body_guard_cmd(cmd, cwd[0] ? cwd : ".", &reason);
    } else if (access(g, F_OK) == 0) {
      grc = run_external_guard(g, claude_payload.data, &reason);
    }
    if (grc == 2 && reason.len > 0) {
      agy_deny(reason.data);
      buf_free(&reason);
      jval_free(croot);
      buf_free(&claude_payload);
      return 0;
    }
    buf_free(&reason);
  }

  jval_free(croot);
  buf_free(&claude_payload);
  return agy_allow();
}

static const char *base_name(const char *p) {
  const char *s = strrchr(p, '/');
  return s ? s + 1 : p;
}

int main(int argc, char **argv) {
  const char *raw_cmd = (argc > 0) ? base_name(argv[0]) : "claude-hooks";
  int arg_idx = 1;
  if (strcmp(raw_cmd, "claude-hooks") == 0) {
    if (argc < 2) {
      fprintf(stderr, "usage: claude-hooks <subcommand> [args...]\n");
      return 2;
    }
    raw_cmd = argv[1];
    arg_idx = 2;
  }
  size_t clen = strlen(raw_cmd);
  if (clen > 3 && strcmp(raw_cmd + clen - 3, ".sh") == 0) clen -= 3;
  char *cmd = xstrdup_n(raw_cmd, clen);

  if (strcmp(cmd, "shell-routing") == 0) {
    free(cmd);
    return run_shell_routing();
  }

  char *raw = read_fd_all(STDIN_FILENO, NULL);
  JVal *root = jparse(raw);
  free(raw);

  int rc = 0;
  if (strcmp(cmd, "pre-bash") == 0) {
    rc = run_pre_bash(root);
  } else if (strcmp(cmd, "shell-guard") == 0) {
    rc = run_shell_guard(root);
  } else if (strcmp(cmd, "search-guard") == 0) {
    rc = run_search_guard(root);
  } else if (strcmp(cmd, "pr-body-guard") == 0) {
    rc = run_pr_body_guard(root);
  } else if (strcmp(cmd, "browser-file-guard") == 0) {
    rc = run_browser_file_guard(root);
  } else if (strcmp(cmd, "vesalius-language-guard") == 0) {
    rc = run_vesalius_language_guard(root);
  } else if (strcmp(cmd, "context-handoff") == 0) {
    rc = run_context_handoff(root, (arg_idx < argc) ? argv[arg_idx] : NULL);
  } else if (strcmp(cmd, "agy-guard") == 0) {
    rc = run_agy_guard(root, argc - arg_idx, argv + arg_idx);
  } else {
    fprintf(stderr, "claude-hooks: unknown subcommand '%s'\n", cmd);
    rc = 2;
  }

  free(cmd);
  jval_free(root);
  return rc;
}
