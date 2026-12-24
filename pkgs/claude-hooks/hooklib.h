#ifndef CLAUDE_HOOKLIB_H
#define CLAUDE_HOOKLIB_H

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


static inline void *xmalloc(size_t n) {
  void *p = malloc(n ? n : 1);
  if (!p) abort();
  return p;
}

static inline void *xrealloc(void *p, size_t n) {
  void *q = realloc(p, n ? n : 1);
  if (!q) abort();
  return q;
}

static inline char *xstrdup_n(const char *s, size_t n) {
  char *p = xmalloc(n + 1);
  if (n) memcpy(p, s, n);
  p[n] = '\0';
  return p;
}

static inline char *xstrdup(const char *s) {
  return xstrdup_n(s, strlen(s));
}

typedef struct {
  char *data;
  size_t len;
  size_t cap;
} Buf;

static inline void buf_init(Buf *b) {
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
}

static inline void buf_free(Buf *b) {
  free(b->data);
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
}

static inline void buf_reserve(Buf *b, size_t extra) {
  if (extra >= (size_t)PTRDIFF_MAX - b->len) abort();
  size_t need = b->len + extra + 1;
  if (need <= b->cap) return;
  size_t ncap = b->cap ? b->cap * 2 : 256;
  while (ncap < need) ncap *= 2;
  b->data = xrealloc(b->data, ncap);
  b->cap = ncap;
}

static inline void buf_put_n(Buf *b, const char *s, size_t n) {
  buf_reserve(b, n);
  if (n) memcpy(b->data + b->len, s, n);
  b->len += n;
  b->data[b->len] = '\0';
}

static inline void buf_put(Buf *b, const char *s) {
  buf_put_n(b, s, strlen(s));
}

static inline void buf_putc(Buf *b, char c) {
  buf_reserve(b, 1);
  b->data[b->len++] = c;
  b->data[b->len] = '\0';
}

__attribute__((format(printf, 2, 0)))
static inline void buf_vprintf(Buf *b, const char *fmt, va_list ap) {
  va_list again;
  va_copy(again, ap);
  buf_reserve(b, 0);
  size_t room = b->cap - b->len;
  int n = vsnprintf(b->data + b->len, room, fmt, ap);
  if (n >= 0 && (size_t)n >= room) {
    buf_reserve(b, (size_t)n);
    vsnprintf(b->data + b->len, (size_t)n + 1, fmt, again);
  }
  va_end(again);
  if (n > 0) b->len += (size_t)n;
  b->data[b->len] = '\0';
}

__attribute__((format(printf, 2, 3)))
static inline void buf_printf(Buf *b, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  buf_vprintf(b, fmt, ap);
  va_end(ap);
}

static inline char *buf_take(Buf *b) {
  if (!b->data) return xstrdup("");
  char *out = b->data;
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
  return out;
}

static inline bool env_nonempty(const char *name) {
  const char *v = getenv(name);
  return v && v[0] != '\0';
}

static inline bool read_into(int fd, Buf *b) {
  for (;;) {
    buf_reserve(b, 16384);
    ssize_t r = read(fd, b->data + b->len, 16384);
    if (r > 0) b->len += (size_t)r;
    b->data[b->len] = '\0';
    if (r == 0) return true;
    if (r < 0 && errno != EINTR) return false;
  }
}

static inline char *read_fd_all(int fd, size_t *out_len) {
  Buf b;
  buf_init(&b);
  read_into(fd, &b);
  if (out_len) *out_len = b.len;
  return buf_take(&b);
}

static inline char *read_file_all(const char *path, size_t *out_len) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) return NULL;
  Buf b;
  buf_init(&b);
  bool ok = read_into(fd, &b);
  close(fd);
  if (!ok) {
    buf_free(&b);
    return NULL;
  }
  if (out_len) *out_len = b.len;
  return buf_take(&b);
}

static inline bool write_all(int fd, const char *s, size_t n) {
  while (n > 0) {
    ssize_t w = write(fd, s, n);
    if (w > 0) {
      s += w;
      n -= (size_t)w;
    } else if (w == 0 || errno != EINTR) {
      return false;
    }
  }
  return true;
}

__attribute__((format(printf, 2, 3)))
static inline void fd_printf(int fd, const char *fmt, ...) {
  Buf b;
  buf_init(&b);
  va_list ap;
  va_start(ap, fmt);
  buf_vprintf(&b, fmt, ap);
  va_end(ap);
  write_all(fd, b.data, b.len);
  buf_free(&b);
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

static inline JVal *jval_new(JType t) {
  JVal *v = xmalloc(sizeof(JVal));
  memset(v, 0, sizeof(*v));
  v->type = t;
  return v;
}

static inline void jval_free(JVal *v) {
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

static inline void jskip_ws(JParser *jp) {
  while (*jp->p == ' ' || *jp->p == '\t' || *jp->p == '\n' || *jp->p == '\r') jp->p++;
}

static inline int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static inline bool parse_hex4(const char *p, uint32_t *out) {
  uint32_t v = 0;
  for (int i = 0; i < 4; i++) {
    int d = hex_val(p[i]);
    if (d < 0) return false;
    v = (v << 4) | (uint32_t)d;
  }
  *out = v;
  return true;
}

static inline void buf_put_utf8(Buf *b, uint32_t cp) {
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

static inline char *jparse_raw_str(JParser *jp) {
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
      const char *run = jp->p;
      while ((unsigned char)*jp->p >= 0x20 && *jp->p != '"' && *jp->p != '\\') jp->p++;
      buf_put_n(&b, run, (size_t)(jp->p - run));
    }
  }
  if (*jp->p != '"') {
    buf_free(&b);
    return NULL;
  }
  jp->p++;
  return buf_take(&b);
}

static inline JVal *jparse_val(JParser *jp);

static inline JVal *jparse_arr(JParser *jp) {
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

static inline JVal *jparse_obj(JParser *jp) {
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

static inline JVal *jparse_num(JParser *jp) {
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

static inline JVal *jparse_val(JParser *jp) {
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

static inline JVal *jparse(const char *text) {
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

static inline const JVal *jobj_get(const JVal *obj, const char *key) {
  if (!obj || obj->type != J_OBJ) return NULL;
  for (size_t i = obj->u.obj.len; i > 0; i--) {
    if (strcmp(obj->u.obj.entries[i - 1].key, key) == 0) {
      return obj->u.obj.entries[i - 1].val;
    }
  }
  return NULL;
}

static inline const char *jobj_str(const JVal *obj, const char *key) {
  const JVal *v = jobj_get(obj, key);
  return (v && v->type == J_STR) ? v->u.s : NULL;
}

static inline void jwrite_str(Buf *b, const char *s) {
  buf_putc(b, '"');
  for (const char *run = s;; s++) {
    unsigned char c = (unsigned char)*s;
    if (c >= 0x20 && c != '"' && c != '\\') continue;
    buf_put_n(b, run, (size_t)(s - run));
    if (!c) break;
    run = s + 1;
    switch (c) {
      case '"': buf_put(b, "\\\""); break;
      case '\\': buf_put(b, "\\\\"); break;
      case '\b': buf_put(b, "\\b"); break;
      case '\f': buf_put(b, "\\f"); break;
      case '\n': buf_put(b, "\\n"); break;
      case '\r': buf_put(b, "\\r"); break;
      case '\t': buf_put(b, "\\t"); break;
      default: buf_printf(b, "\\u%04x", c); break;
    }
  }
  buf_putc(b, '"');
}

static inline void jwrite_val(Buf *b, const JVal *v) {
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

static inline bool re_match_whole(const char *text, const char *pattern, int cflags, regmatch_t *pm, size_t nm) {
  regex_t re;
  if (regcomp(&re, pattern, REG_EXTENDED | cflags) != 0) return false;
  bool hit = regexec(&re, text, nm, pm, 0) == 0;
  regfree(&re);
  return hit;
}

static inline bool mkdir_p(const char *path) {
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

static inline void claude_deny(const char *reason) {
  Buf out;
  buf_init(&out);
  buf_put(&out, "{\"hookSpecificOutput\":{\"hookEventName\":\"PreToolUse\",\"permissionDecision\":\"deny\",\"permissionDecisionReason\":");
  jwrite_str(&out, reason);
  buf_put(&out, "}}\n");
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&out);
}

#endif
