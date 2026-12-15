#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "hooklib.h"

#include <curl/curl.h>
#include <dirent.h>
#include <math.h>
#include <sys/time.h>
#include <time.h>

#define ENDPOINT "https://generativelanguage.googleapis.com/v1beta/decisions"
#define MODEL "gemini-decision-1"
#define KEYCHAIN_SERVICE "gemini-api-key"
#define TIMEOUT_MS 2500L
#define MAX_PROMPT_UNITS 8000
#define MAX_DESCRIPTION_UNITS 400
#define MIN_PROMPT_UNITS 12
#define SKILL_THRESHOLD 0.6
#define NONE_CEILING 0.5
#define INTENT_THRESHOLD 0.2
#define MAX_SKILLS 3
#define MAX_INTENTS 2

typedef struct {
  char *name;
  char *description;
} Skill;

typedef struct {
  Skill *items;
  size_t len;
  size_t cap;
} SkillList;

typedef struct {
  const char *name;
  double p;
} Pick;

typedef enum { KIND_VESALIUS, KIND_CODEDB } RepoKind;

static const char *const SEARCH_INTENTS[][2] = {
  {"none", "The request does not need to read or understand code in this repository."},
  {"recon", "Survey, audit, or get an overview of an unfamiliar codebase or a whole repository."},
  {"file_name", "Find a file whose name or path is known or partly known."},
  {"identifier", "Find where an identifier, string, config key, or error message appears."},
  {"symbol", "Explain one named function, type, or module: its definition, callers, or imports."},
  {"feature", "Find all code behind a feature or behavior described in plain words."},
  {"call_chain", "Trace how control flows from one function to another."},
};

static const char *const SEARCH_HINTS[][3] = {
  {"recon", "`vesalius architecture --repo <repo>`, then `vesalius outline` on long files.", "`codedb <repo> tree`, then `codedb <repo> outline FILE` on long files."},
  {"file_name", "`bfd` with one or two terms, or `mcp__fff__find_files` for a fuzzy name.", "`bfd` with one or two terms, or `mcp__fff__find_files` for a fuzzy name."},
  {"identifier", "`bgrep PAT DIR`, `mcp__fff__grep` with `definitions_only` for a declaration, or `mcp__fff__multi_grep` for several spellings.", "`bgrep PAT DIR`, `mcp__fff__grep` with `definitions_only` for a declaration, or `mcp__fff__multi_grep` for several spellings."},
  {"symbol", "`vesalius usages NAME --repo <repo>` for callers and imports, `codedb <repo> explain NAME` for the definition.", "`codedb <repo> explain NAME`."},
  {"feature", "`vesalius feature-map --repo <repo>` with the question in plain words.", "`codedb <repo> context --local` with the question in plain words."},
  {"call_chain", "`codedb <repo> callpath FROM TO`.", "`codedb <repo> callpath FROM TO`."},
};

#define INTENT_COUNT (sizeof(SEARCH_HINTS) / sizeof(SEARCH_HINTS[0]))

static size_t utf8_seq_len(unsigned char c) {
  if (c < 0x80) return 1;
  if ((c & 0xE0) == 0xC0) return 2;
  if ((c & 0xF0) == 0xE0) return 3;
  if ((c & 0xF8) == 0xF0) return 4;
  return 1;
}

static size_t utf16_units(const char *s, size_t n) {
  size_t units = 0;
  for (size_t i = 0; i < n;) {
    size_t step = utf8_seq_len((unsigned char)s[i]);
    units += step == 4 ? 2 : 1;
    i += step;
  }
  return units;
}

static size_t utf16_prefix_bytes(const char *s, size_t max_units) {
  size_t units = 0, i = 0, n = strlen(s);
  while (i < n) {
    size_t step = utf8_seq_len((unsigned char)s[i]);
    size_t add = step == 4 ? 2 : 1;
    if (units + add > max_units) break;
    units += add;
    i += step;
  }
  return i > n ? n : i;
}

static bool is_js_space(const char *s, size_t *len) {
  unsigned char c = (unsigned char)s[0];
  if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') {
    *len = 1;
    return true;
  }
  static const char *const wide[] = {
    "\xC2\xA0", "\xE1\x9A\x80", "\xE2\x80\x80", "\xE2\x80\x81", "\xE2\x80\x82", "\xE2\x80\x83",
    "\xE2\x80\x84", "\xE2\x80\x85", "\xE2\x80\x86", "\xE2\x80\x87", "\xE2\x80\x88", "\xE2\x80\x89",
    "\xE2\x80\x8A", "\xE2\x80\xA8", "\xE2\x80\xA9", "\xE2\x80\xAF", "\xE2\x81\x9F", "\xE3\x80\x80",
    "\xEF\xBB\xBF",
  };
  for (size_t i = 0; i < sizeof(wide) / sizeof(wide[0]); i++) {
    size_t wl = strlen(wide[i]);
    if (strncmp(s, wide[i], wl) == 0) {
      *len = wl;
      return true;
    }
  }
  return false;
}

static char *js_trim(const char *s) {
  size_t n = strlen(s), start = 0, len = 0;
  while (start < n && is_js_space(s + start, &len)) start += len;
  size_t end = n;
  for (;;) {
    size_t back = 0;
    for (size_t k = 1; k <= 3 && k <= end - start; k++) {
      size_t l = 0;
      if (is_js_space(s + end - k, &l) && l == k) {
        back = k;
        break;
      }
    }
    if (!back) break;
    end -= back;
  }
  return xstrdup_n(s + start, end - start);
}

static void js_number(Buf *b, double x) {
  if (!isfinite(x)) {
    buf_put(b, "null");
    return;
  }
  if (x == 0) {
    buf_putc(b, '0');
    return;
  }
  if (x < 0) {
    buf_putc(b, '-');
    x = -x;
  }
  char sci[64];
  for (int prec = 1; prec <= 17; prec++) {
    snprintf(sci, sizeof sci, "%.*e", prec - 1, x);
    if (strtod(sci, NULL) == x) break;
  }
  char digits[32];
  size_t k = 0;
  const char *p = sci;
  for (; *p && *p != 'e'; p++) {
    if (isdigit((unsigned char)*p)) digits[k++] = *p;
  }
  while (k > 1 && digits[k - 1] == '0') k--;
  digits[k] = '\0';
  int n = atoi(p + 1) + 1;
  int ik = (int)k;
  if (ik <= n && n <= 21) {
    buf_put(b, digits);
    for (int i = 0; i < n - ik; i++) buf_putc(b, '0');
  } else if (0 < n && n <= 21) {
    buf_put_n(b, digits, (size_t)n);
    buf_putc(b, '.');
    buf_put(b, digits + n);
  } else if (-6 < n && n <= 0) {
    buf_put(b, "0.");
    for (int i = 0; i < -n; i++) buf_putc(b, '0');
    buf_put(b, digits);
  } else {
    buf_putc(b, digits[0]);
    if (ik > 1) {
      buf_putc(b, '.');
      buf_put(b, digits + 1);
    }
    buf_printf(b, "e%c%d", n - 1 >= 0 ? '+' : '-', abs(n - 1));
  }
}

static void js_fixed2(Buf *b, double x) {
  double scaled = x * 100.0;
  if (x >= 0 && scaled == floor(scaled) + 0.5) {
    double n = ceil(scaled);
    buf_printf(b, "%.0f.%02.0f", floor(n / 100.0), fmod(n, 100.0));
    return;
  }
  buf_printf(b, "%.2f", x);
}

static bool as_number(const JVal *v, double *out) {
  if (!v || v->type != J_NUM) return false;
  *out = strtod(v->u.s, NULL);
  return true;
}

static int collate_weight(unsigned char c) {
  static const char icu_punct[] = " \t\n\r\v\f_-,;:!?.'\"()[]{}@*/\\&#%`^+<=>|~$";
  if (c >= 0x80) return 1000 + c;
  if (isalpha(c)) return 500 + tolower(c);
  if (isdigit(c)) return 400 + c;
  const char *hit = strchr(icu_punct, c);
  return hit ? (int)(hit - icu_punct) : 300 + c;
}

static int collate(const char *a, const char *b) {
  const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
  for (; *x && *y; x++, y++) {
    int wx = collate_weight(*x), wy = collate_weight(*y);
    if (wx != wy) return wx - wy;
  }
  if (*x || *y) return *x ? 1 : -1;
  for (x = (const unsigned char *)a, y = (const unsigned char *)b; *x && *y; x++, y++) {
    if (*x != *y) return islower(*x) ? -1 : 1;
  }
  return 0;
}

static int skill_cmp(const void *a, const void *b) {
  return collate(((const Skill *)a)->name, ((const Skill *)b)->name);
}

typedef struct {
  char **lines;
  size_t len;
} Lines;

static void split_lines(char *text, Lines *out) {
  out->lines = NULL;
  out->len = 0;
  size_t cap = 0;
  char *p = text;
  for (;;) {
    char *nl = strchr(p, '\n');
    if (nl) *nl = '\0';
    size_t l = strlen(p);
    if (l && p[l - 1] == '\r') p[l - 1] = '\0';
    if (out->len == cap) {
      cap = cap ? cap * 2 : 32;
      out->lines = xrealloc(out->lines, cap * sizeof(char *));
    }
    out->lines[out->len++] = p;
    if (!nl) break;
    p = nl + 1;
  }
}

static size_t indent_of(const char *line) {
  size_t i = 0;
  while (line[i] == ' ') i++;
  return i;
}

static bool blank_line(const char *line) {
  for (; *line; line++) {
    if (*line != ' ' && *line != '\t') return false;
  }
  return true;
}

static bool plain_is_string(const char *v) {
  static const char *const words[] = {"null", "Null", "NULL", "~", "true", "True", "TRUE", "false", "False", "FALSE", ".inf", ".Inf", ".INF", "-.inf", "-.Inf", "-.INF", "+.inf", ".nan", ".NaN", ".NAN"};
  for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
    if (strcmp(v, words[i]) == 0) return false;
  }
  if (!*v) return false;
  if (re_match_whole(v, "^[-+]?[0-9]+$", REG_EXTENDED, NULL, 0)) return false;
  if (re_match_whole(v, "^0o[0-7]+$", REG_EXTENDED, NULL, 0)) return false;
  if (re_match_whole(v, "^0x[0-9a-fA-F]+$", REG_EXTENDED, NULL, 0)) return false;
  if (re_match_whole(v, "^[-+]?(\\.[0-9]+|[0-9]+(\\.[0-9]*)?)([eE][-+]?[0-9]+)?$", REG_EXTENDED, NULL, 0)) return false;
  return true;
}

static char *strip_plain_comment(const char *s) {
  for (const char *p = s; *p; p++) {
    if (*p == '#' && (p == s || p[-1] == ' ' || p[-1] == '\t')) return xstrdup_n(s, (size_t)(p - s));
  }
  return xstrdup(s);
}

static char *rtrim_ws(char *s) {
  size_t n = strlen(s);
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
  return s;
}

static const char *ltrim_ws(const char *s) {
  while (*s == ' ' || *s == '\t') s++;
  return s;
}

static void fold_join(Buf *b, Lines *L, size_t from, size_t to, const char *first) {
  buf_put(b, first);
  size_t empties = 0;
  for (size_t i = from; i < to; i++) {
    if (blank_line(L->lines[i])) {
      empties++;
      continue;
    }
    if (empties) {
      for (size_t e = 0; e < empties; e++) buf_putc(b, '\n');
      empties = 0;
    } else if (b->len) {
      buf_putc(b, ' ');
    }
    char *part = xstrdup(ltrim_ws(L->lines[i]));
    buf_put(b, rtrim_ws(part));
    free(part);
  }
}

static char *parse_block_scalar(Lines *L, size_t *i, const char *header) {
  char style = header[0];
  char chomp = 'c';
  for (const char *h = header + 1; *h && *h != ' ' && *h != '#'; h++) {
    if (*h == '-') chomp = 's';
    else if (*h == '+') chomp = 'k';
  }
  size_t start = *i + 1, end = start, indent = 0;
  while (end < L->len) {
    const char *line = L->lines[end];
    if (!blank_line(line)) {
      size_t in = indent_of(line);
      if (in == 0) break;
      if (!indent) indent = in;
      if (in < indent) break;
    }
    end++;
  }
  size_t last = end;
  while (last > start && blank_line(L->lines[last - 1])) last--;
  Buf b;
  buf_init(&b);
  bool prev_more = false, have_line = false;
  size_t empties = 0;
  for (size_t k = start; k < last; k++) {
    const char *line = L->lines[k];
    if (blank_line(line)) {
      empties++;
      continue;
    }
    const char *content = strlen(line) >= indent ? line + indent : "";
    bool more = content[0] == ' ' || content[0] == '\t';
    if (!have_line) {
      for (size_t e = 0; e < empties; e++) buf_putc(&b, '\n');
    } else if (style == '|') {
      buf_putc(&b, '\n');
      for (size_t e = 0; e < empties; e++) buf_putc(&b, '\n');
    } else if (empties) {
      for (size_t e = 0; e < empties + ((more || prev_more) ? 1 : 0); e++) buf_putc(&b, '\n');
    } else {
      buf_putc(&b, (more || prev_more) ? '\n' : ' ');
    }
    empties = 0;
    buf_put(&b, content);
    prev_more = more;
    have_line = true;
  }
  if (have_line && chomp != 's') {
    buf_putc(&b, '\n');
    if (chomp == 'k') {
      for (size_t k = last; k < end; k++) buf_putc(&b, '\n');
    }
  }
  *i = end - 1;
  return buf_take(&b);
}

static char *parse_quoted(Lines *L, size_t *i, const char *start, char quote) {
  const char *p = start + 1;
  size_t line = *i;
  Buf out;
  buf_init(&out);
  size_t pending_newlines = 0;
  for (;;) {
    if (!*p) {
      line++;
      if (line >= L->len) {
        buf_free(&out);
        return NULL;
      }
      while (out.len && (out.data[out.len - 1] == ' ' || out.data[out.len - 1] == '\t')) out.data[--out.len] = '\0';
      if (blank_line(L->lines[line])) {
        pending_newlines++;
        p = "";
        continue;
      }
      if (pending_newlines) {
        for (size_t e = 0; e < pending_newlines; e++) buf_putc(&out, '\n');
        pending_newlines = 0;
      } else {
        buf_putc(&out, ' ');
      }
      p = ltrim_ws(L->lines[line]);
      continue;
    }
    if (quote == '\'' && *p == '\'') {
      if (p[1] == '\'') {
        buf_putc(&out, '\'');
        p += 2;
        continue;
      }
      break;
    }
    if (quote == '"' && *p == '"') break;
    if (quote == '"' && *p == '\\') {
      char e = p[1];
      if (e == '\0') {
        line++;
        if (line >= L->len) {
          buf_free(&out);
          return NULL;
        }
        p = ltrim_ws(L->lines[line]);
        continue;
      }
      p += 2;
      switch (e) {
        case '"': buf_putc(&out, '"'); break;
        case '\\': buf_putc(&out, '\\'); break;
        case '/': buf_putc(&out, '/'); break;
        case 'n': buf_putc(&out, '\n'); break;
        case 't': buf_putc(&out, '\t'); break;
        case 'r': buf_putc(&out, '\r'); break;
        case 'b': buf_putc(&out, '\b'); break;
        case 'f': buf_putc(&out, '\f'); break;
        case '0': buf_putc(&out, '\0'); break;
        case ' ': buf_putc(&out, ' '); break;
        case 'e': buf_putc(&out, 0x1b); break;
        case 'N': buf_put(&out, "\xC2\x85"); break;
        case '_': buf_put(&out, "\xC2\xA0"); break;
        case 'L': buf_put(&out, "\xE2\x80\xA8"); break;
        case 'P': buf_put(&out, "\xE2\x80\xA9"); break;
        case 'x':
        case 'u':
        case 'U': {
          int width = e == 'x' ? 2 : e == 'u' ? 4 : 8;
          uint32_t cp = 0;
          for (int k = 0; k < width; k++) {
            int d = hex_val(p[k]);
            if (d < 0) {
              buf_free(&out);
              return NULL;
            }
            cp = (cp << 4) | (uint32_t)d;
          }
          p += width;
          buf_put_utf8(&out, cp);
          break;
        }
        default:
          buf_free(&out);
          return NULL;
      }
      continue;
    }
    buf_putc(&out, *p);
    p++;
  }
  *i = line;
  return buf_take(&out);
}

static char *parse_plain(Lines *L, size_t *i, const char *first) {
  char *head = strip_plain_comment(first);
  rtrim_ws(head);
  size_t end = *i + 1;
  while (end < L->len) {
    const char *line = L->lines[end];
    if (!blank_line(line) && (indent_of(line) == 0 || ltrim_ws(line)[0] == '#')) break;
    end++;
  }
  size_t last = end;
  while (last > *i + 1 && blank_line(L->lines[last - 1])) last--;
  Buf tail;
  buf_init(&tail);
  fold_join(&tail, L, *i + 1, last, "");
  Buf b;
  buf_init(&b);
  buf_put(&b, head);
  if (tail.len) {
    if (b.len && tail.data[0] != '\n') buf_putc(&b, ' ');
    buf_put(&b, tail.data);
  }
  buf_free(&tail);
  free(head);
  if (last > *i + 1) *i = last - 1;
  return buf_take(&b);
}

static void skip_nested(Lines *L, size_t *i) {
  size_t k = *i + 1;
  while (k < L->len && (blank_line(L->lines[k]) || indent_of(L->lines[k]) > 0 || L->lines[k][0] == '-')) k++;
  *i = k - 1;
}

static bool parse_front_value(Lines *L, size_t *i, const char *value, char **out) {
  *out = NULL;
  value = ltrim_ws(value);
  if (!*value || *value == '#') {
    size_t before = *i;
    skip_nested(L, i);
    if (*i == before) return true;
    return false;
  }
  if (*value == '>' || *value == '|') {
    *out = parse_block_scalar(L, i, value);
    return true;
  }
  if (*value == '"' || *value == '\'') {
    *out = parse_quoted(L, i, value, *value);
    return *out != NULL;
  }
  if (*value == '[' || *value == '{' || *value == '&' || *value == '*' || *value == '!') return false;
  char *plain = parse_plain(L, i, value);
  if (!plain_is_string(plain)) {
    free(plain);
    return false;
  }
  *out = plain;
  return true;
}

static bool parse_skill(const char *markdown, Skill *skill) {
  const char *body;
  if (strncmp(markdown, "---\n", 4) == 0) body = markdown + 4;
  else if (strncmp(markdown, "---\r\n", 5) == 0) body = markdown + 5;
  else return false;
  const char *close = NULL;
  for (const char *p = body; (p = strstr(p, "---")) != NULL; p++) {
    if (p > body && p[-1] == '\n') {
      close = p - 1;
      if (close > body && close[-1] == '\r') close--;
      break;
    }
  }
  if (!close) return false;
  char *front = xstrdup_n(body, (size_t)(close - body));
  Lines L;
  split_lines(front, &L);
  char *name = NULL, *description = NULL;
  bool name_ok = false, desc_ok = false;
  for (size_t i = 0; i < L.len; i++) {
    const char *line = L.lines[i];
    if (blank_line(line) || line[0] == '#' || indent_of(line) > 0) continue;
    const char *colon = strstr(line, ": ");
    size_t keylen;
    const char *value;
    if (colon) {
      keylen = (size_t)(colon - line);
      value = colon + 2;
    } else {
      size_t l = strlen(line);
      if (!l || line[l - 1] != ':') continue;
      keylen = l - 1;
      value = "";
    }
    char *key = xstrdup_n(line, keylen);
    rtrim_ws(key);
    char *parsed = NULL;
    bool is_string = parse_front_value(&L, &i, value, &parsed) && parsed;
    if (strcmp(key, "name") == 0) {
      free(name);
      name = is_string ? parsed : NULL;
      name_ok = is_string;
      if (!is_string) free(parsed);
    } else if (strcmp(key, "description") == 0) {
      free(description);
      description = is_string ? parsed : NULL;
      desc_ok = is_string;
      if (!is_string) free(parsed);
    } else {
      free(parsed);
    }
    free(key);
  }
  free(L.lines);
  free(front);
  if (!name_ok || !desc_ok) {
    free(name);
    free(description);
    return false;
  }
  char *trimmed = js_trim(description);
  free(description);
  trimmed[utf16_prefix_bytes(trimmed, MAX_DESCRIPTION_UNITS)] = '\0';
  skill->name = name;
  skill->description = trimmed;
  return true;
}

static void load_skills(const char *dir, SkillList *out) {
  memset(out, 0, sizeof(*out));
  DIR *d = opendir(dir);
  if (!d) return;
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (ent->d_name[0] == '.') continue;
    Buf path;
    buf_init(&path);
    buf_printf(&path, "%s/%s/SKILL.md", dir, ent->d_name);
    char *text = read_file_all(path.data, NULL);
    buf_free(&path);
    if (!text) continue;
    Skill skill;
    if (parse_skill(text, &skill)) {
      if (out->len == out->cap) {
        out->cap = out->cap ? out->cap * 2 : 64;
        out->items = xrealloc(out->items, out->cap * sizeof(Skill));
      }
      out->items[out->len++] = skill;
    }
    free(text);
  }
  closedir(d);
  qsort(out->items, out->len, sizeof(Skill), skill_cmp);
}

static bool path_exists(const char *dir, const char *name) {
  Buf p;
  buf_init(&p);
  buf_printf(&p, "%s/%s", dir, name);
  struct stat st;
  bool ok = stat(p.data, &st) == 0;
  buf_free(&p);
  return ok;
}

static char *parent_dir(const char *dir) {
  size_t n = strlen(dir);
  while (n > 1 && dir[n - 1] == '/') n--;
  while (n > 0 && dir[n - 1] != '/') n--;
  if (n == 0) return xstrdup(".");
  while (n > 1 && dir[n - 1] == '/') n--;
  return xstrdup_n(dir, n);
}

static RepoKind repo_kind(const char *cwd) {
  char *dir = xstrdup(cwd);
  for (;;) {
    if (path_exists(dir, "tsconfig.json") || path_exists(dir, "package.json") || path_exists(dir, "Package.swift")) {
      free(dir);
      return KIND_VESALIUS;
    }
    char *up = parent_dir(dir);
    bool root = strcmp(up, dir) == 0;
    if (path_exists(dir, ".git") || path_exists(dir, ".jj") || root) {
      free(up);
      free(dir);
      return KIND_CODEDB;
    }
    free(dir);
    dir = up;
  }
}

static char *build_request(const char *prompt, const SkillList *skills) {
  Buf b;
  buf_init(&b);
  buf_put(&b, "{\"model\":\"" MODEL "\",\"input\":");
  Buf input;
  buf_init(&input);
  buf_put(&input, "Request a user sent to a coding agent:\n");
  buf_put_n(&input, prompt, utf16_prefix_bytes(prompt, MAX_PROMPT_UNITS));
  jwrite_str(&b, input.data);
  buf_free(&input);
  buf_put(&b, ",\"questions\":{\"search\":{\"type\":\"choice\",\"instructions\":\"Which code search does a coding agent need first to answer this request?\",\"criteria\":{");
  for (size_t i = 0; i < sizeof(SEARCH_INTENTS) / sizeof(SEARCH_INTENTS[0]); i++) {
    if (i) buf_putc(&b, ',');
    jwrite_str(&b, SEARCH_INTENTS[i][0]);
    buf_putc(&b, ':');
    jwrite_str(&b, SEARCH_INTENTS[i][1]);
  }
  buf_put(&b, "}}");
  for (size_t i = 0; i < skills->len; i++) {
    buf_printf(&b, ",\"skill_%zu\":{\"type\":\"noul\",\"instructions\":", i);
    Buf text;
    buf_init(&text);
    buf_printf(&text, "Should a coding agent load the \"%s\" skill for this request? The skill says: %s", skills->items[i].name, skills->items[i].description);
    jwrite_str(&b, text.data);
    buf_free(&text);
    buf_putc(&b, '}');
  }
  buf_put(&b, "}}");
  return buf_take(&b);
}

static bool answer_kind(const JVal *v, const char *type) {
  if (!v || v->type != J_OBJ) return false;
  const char *t = jobj_str(v, "type");
  if (!t) return false;
  if (strcmp(t, "noul") == 0) {
    const JVal *n = jobj_get(v, "noul");
    return strcmp(type, "noul") == 0 && n && n->type == J_NUM;
  }
  if (strcmp(t, "choice") == 0) {
    const JVal *probs = jobj_get(v, "probabilities");
    return strcmp(type, "choice") == 0 && jobj_str(v, "choice") && probs && probs->type == J_OBJ;
  }
  return false;
}

static void sort_picks(Pick *picks, size_t n) {
  for (size_t i = 1; i < n; i++) {
    Pick key = picks[i];
    size_t j = i;
    while (j > 0 && picks[j - 1].p < key.p) {
      picks[j] = picks[j - 1];
      j--;
    }
    picks[j] = key;
  }
}

typedef struct {
  Pick skills[MAX_SKILLS];
  size_t nskills;
  Pick search[MAX_INTENTS];
  size_t nsearch;
} Route;

static void interpret(const JVal *response, const SkillList *skills, Route *route) {
  memset(route, 0, sizeof(*route));
  const JVal *answers = (response && response->type == J_OBJ) ? jobj_get(response, "answers") : NULL;
  if (answers && answers->type != J_OBJ) answers = NULL;
  Pick *all = xmalloc((skills->len + 1) * sizeof(Pick));
  size_t n = 0;
  for (size_t i = 0; i < skills->len && answers; i++) {
    char key[32];
    snprintf(key, sizeof key, "skill_%zu", i);
    const JVal *answer = jobj_get(answers, key);
    double p;
    if (answer_kind(answer, "noul") && as_number(jobj_get(answer, "noul"), &p) && p >= SKILL_THRESHOLD) {
      all[n].name = skills->items[i].name;
      all[n].p = p;
      n++;
    }
  }
  sort_picks(all, n);
  route->nskills = n < MAX_SKILLS ? n : MAX_SKILLS;
  memcpy(route->skills, all, route->nskills * sizeof(Pick));
  free(all);
  const JVal *search = answers ? jobj_get(answers, "search") : NULL;
  if (!answer_kind(search, "choice")) return;
  const JVal *probs = jobj_get(search, "probabilities");
  double none = 0;
  if (!as_number(jobj_get(probs, "none"), &none)) none = 0;
  if (none >= NONE_CEILING) return;
  Pick intents[INTENT_COUNT];
  size_t m = 0;
  for (size_t i = 0; i < INTENT_COUNT; i++) {
    double p = 0;
    if (!as_number(jobj_get(probs, SEARCH_HINTS[i][0]), &p)) p = 0;
    if (p >= INTENT_THRESHOLD) {
      intents[m].name = SEARCH_HINTS[i][0];
      intents[m].p = p;
      m++;
    }
  }
  sort_picks(intents, m);
  route->nsearch = m < MAX_INTENTS ? m : MAX_INTENTS;
  memcpy(route->search, intents, route->nsearch * sizeof(Pick));
}

static const char *hint_for(const char *intent, RepoKind kind) {
  for (size_t i = 0; i < INTENT_COUNT; i++) {
    if (strcmp(SEARCH_HINTS[i][0], intent) == 0) return SEARCH_HINTS[i][kind == KIND_VESALIUS ? 1 : 2];
  }
  return "";
}

static char *render(const Route *route, RepoKind kind) {
  if (!route->nskills && !route->nsearch) return NULL;
  Buf b;
  buf_init(&b);
  buf_put(&b, "signpost (Gemini Decision 1) suggests:");
  if (route->nskills) {
    buf_put(&b, "\n- Skills that may fit: ");
    for (size_t i = 0; i < route->nskills; i++) {
      if (i) buf_put(&b, ", ");
      buf_printf(&b, "%s (", route->skills[i].name);
      js_fixed2(&b, route->skills[i].p);
      buf_putc(&b, ')');
    }
    buf_put(&b, ". Load one only if it matches the task.");
  }
  for (size_t i = 0; i < route->nsearch; i++) {
    buf_printf(&b, "\n- Code search (%s, ", route->search[i].name);
    js_fixed2(&b, route->search[i].p);
    buf_printf(&b, "): %s", hint_for(route->search[i].name, kind));
  }
  return buf_take(&b);
}

static void write_picks(Buf *b, const Pick *picks, size_t n, const char *label) {
  buf_putc(b, '[');
  for (size_t i = 0; i < n; i++) {
    if (i) buf_putc(b, ',');
    buf_printf(b, "{\"%s\":", label);
    jwrite_str(b, picks[i].name);
    buf_put(b, ",\"p\":");
    js_number(b, picks[i].p);
    buf_putc(b, '}');
  }
  buf_putc(b, ']');
}

static void log_entry(const char *fields) {
  const char *state = getenv("XDG_STATE_HOME");
  Buf dir;
  buf_init(&dir);
  if (state && *state) buf_printf(&dir, "%s/signpost", state);
  else buf_printf(&dir, "%s/.local/state/signpost", getenv("HOME") ? getenv("HOME") : "");
  if (!mkdir_p(dir.data)) {
    buf_free(&dir);
    return;
  }
  buf_put(&dir, "/log.jsonl");
  struct timeval tv;
  gettimeofday(&tv, NULL);
  struct tm tm;
  gmtime_r(&tv.tv_sec, &tm);
  char stamp[32];
  strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S", &tm);
  Buf line;
  buf_init(&line);
  buf_printf(&line, "{\"at\":\"%s.%03dZ\"%s%s}\n", stamp, (int)(tv.tv_usec / 1000), *fields ? "," : "", fields);
  int fd = open(dir.data, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd >= 0) {
    ssize_t w = write(fd, line.data, line.len);
    (void)w;
    close(fd);
  }
  buf_free(&line);
  buf_free(&dir);
}

static void log_error(const char *message) {
  Buf f;
  buf_init(&f);
  buf_put(&f, "\"error\":");
  jwrite_str(&f, message);
  log_entry(f.data);
  buf_free(&f);
}

static char *api_key(void) {
  const char *env = getenv("GEMINI_API_KEY");
  if (env) {
    char *t = js_trim(env);
    if (*t) return t;
    free(t);
  }
  FILE *f = popen("security find-generic-password -s " KEYCHAIN_SERVICE " -w 2>/dev/null", "r");
  if (!f) return NULL;
  char *out = read_fd_all(fileno(f), NULL);
  int status = pclose(f);
  char *key = js_trim(out);
  free(out);
  if (status != 0 || !*key) {
    free(key);
    return NULL;
  }
  return key;
}

static size_t collect_body(char *data, size_t size, size_t nmemb, void *userp) {
  buf_put_n((Buf *)userp, data, size * nmemb);
  return size * nmemb;
}

static double now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static char *run(const JVal *hook) {
  const char *prompt = jobj_str(hook, "prompt");
  if (!prompt) return NULL;
  char *trimmed = js_trim(prompt);
  bool route_it = utf16_units(trimmed, strlen(trimmed)) >= MIN_PROMPT_UNITS && trimmed[0] != '/';
  free(trimmed);
  if (!route_it) return NULL;
  char *key = api_key();
  if (!key) return NULL;
  Buf skills_dir;
  buf_init(&skills_dir);
  buf_printf(&skills_dir, "%s/.claude/skills", getenv("HOME") ? getenv("HOME") : "");
  SkillList skills;
  load_skills(skills_dir.data, &skills);
  buf_free(&skills_dir);
  char *body = build_request(prompt, &skills);

  CURL *curl = curl_easy_init();
  Buf header;
  buf_init(&header);
  buf_printf(&header, "x-goog-api-key: %s", key);
  struct curl_slist *headers = curl_slist_append(NULL, "content-type: application/json");
  headers = curl_slist_append(headers, header.data);
  Buf response;
  buf_init(&response);
  const char *endpoint = getenv("SIGNPOST_ENDPOINT");
  curl_easy_setopt(curl, CURLOPT_URL, endpoint && *endpoint ? endpoint : ENDPOINT);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
  curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, TIMEOUT_MS);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect_body);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
  double started = now_ms();
  CURLcode rc = curl_easy_perform(curl);
  double started_transfer = 0;
  curl_easy_getinfo(curl, CURLINFO_STARTTRANSFER_TIME, &started_transfer);
  long status = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
  long ms = rc == CURLE_OK ? lround(started_transfer * 1000.0) : lround(now_ms() - started);
  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);
  buf_free(&header);
  free(body);
  memset(key, 0, strlen(key));
  free(key);

  char *output = NULL;
  if (rc != CURLE_OK) {
    log_error(rc == CURLE_OPERATION_TIMEDOUT ? "The operation timed out." : curl_easy_strerror(rc));
  } else if (status < 200 || status > 299) {
    Buf f;
    buf_init(&f);
    buf_printf(&f, "\"ms\":%ld,\"status\":%ld", ms, status);
    log_entry(f.data);
    buf_free(&f);
  } else {
    JVal *parsed = jparse(response.data ? response.data : "");
    if (!parsed) {
      log_error("Failed to parse JSON");
    } else {
      Route route;
      interpret(parsed, &skills, &route);
      Buf f;
      buf_init(&f);
      buf_printf(&f, "\"ms\":%ld,\"status\":%ld,\"skills\":", ms, status);
      write_picks(&f, route.skills, route.nskills, "name");
      buf_put(&f, ",\"search\":");
      write_picks(&f, route.search, route.nsearch, "intent");
      log_entry(f.data);
      buf_free(&f);
      const char *cwd = jobj_str(hook, "cwd");
      char here[PATH_MAX];
      if (!cwd) cwd = getcwd(here, sizeof here) ? here : ".";
      char *context = render(&route, repo_kind(cwd));
      if (context) {
        Buf o;
        buf_init(&o);
        buf_put(&o, "{\"hookSpecificOutput\":{\"hookEventName\":\"UserPromptSubmit\",\"additionalContext\":");
        jwrite_str(&o, context);
        buf_put(&o, "}}");
        output = buf_take(&o);
        free(context);
      }
      jval_free(parsed);
    }
  }
  buf_free(&response);
  for (size_t i = 0; i < skills.len; i++) {
    free(skills.items[i].name);
    free(skills.items[i].description);
  }
  free(skills.items);
  return output;
}

int main(void) {
  const char *off = getenv("SIGNPOST_OFF");
  if (off && strcmp(off, "1") == 0) return 0;
  char *raw = read_fd_all(STDIN_FILENO, NULL);
  JVal *hook = jparse(raw);
  free(raw);
  if (!hook) {
    log_error("JSON Parse error: invalid hook input");
    return 0;
  }
  char *output = hook->type == J_OBJ ? run(hook) : NULL;
  if (output) {
    fputs(output, stdout);
    free(output);
  }
  jval_free(hook);
  return 0;
}
