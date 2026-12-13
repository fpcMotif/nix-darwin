#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "hooklib.h"

typedef struct {
  int fd;
  char *buf;
  size_t len;
  size_t cap;
  bool eof;
} LineReader;

static void lr_init(LineReader *lr, int fd) {
  lr->fd = fd;
  lr->buf = NULL;
  lr->len = 0;
  lr->cap = 0;
  lr->eof = false;
}

static void lr_free(LineReader *lr) {
  free(lr->buf);
  lr->buf = NULL;
  lr->len = 0;
  lr->cap = 0;
}

static char *lr_read_line(LineReader *lr) {
  for (;;) {
    for (size_t i = 0; i < lr->len; i++) {
      if (lr->buf[i] == '\n') {
        size_t line_len = i;
        if (line_len > 0 && lr->buf[line_len - 1] == '\r') line_len--;
        char *line = xstrdup_n(lr->buf, line_len);
        size_t rem = lr->len - (i + 1);
        if (rem > 0) memmove(lr->buf, lr->buf + i + 1, rem);
        lr->len = rem;
        return line;
      }
    }
    if (lr->eof) {
      if (lr->len == 0) return NULL;
      size_t line_len = lr->len;
      if (line_len > 0 && lr->buf[line_len - 1] == '\r') line_len--;
      char *line = xstrdup_n(lr->buf, line_len);
      lr->len = 0;
      return line;
    }
    char tmp[4096];
    ssize_t r = read(lr->fd, tmp, sizeof(tmp));
    if (r > 0) {
      size_t need = lr->len + (size_t)r;
      if (need > lr->cap) {
        size_t ncap = lr->cap ? lr->cap : 4096;
        while (ncap < need) ncap *= 2;
        lr->buf = xrealloc(lr->buf, ncap);
        lr->cap = ncap;
      }
      memcpy(lr->buf + lr->len, tmp, (size_t)r);
      lr->len += (size_t)r;
    } else if (r == 0) {
      lr->eof = true;
    } else if (errno != EINTR) {
      lr->eof = true;
    }
  }
}

static bool write_all(int fd, const char *data, size_t len) {
  size_t off = 0;
  while (off < len) {
    ssize_t w = write(fd, data + off, len - off);
    if (w > 0) {
      off += (size_t)w;
    } else if (w < 0 && errno == EINTR) {
      continue;
    } else {
      return false;
    }
  }
  return true;
}

static bool write_line(int fd, const char *line) {
  size_t len = strlen(line);
  if (len > 0 && !write_all(fd, line, len)) return false;
  return write_all(fd, "\n", 1);
}

static void normalize_dir_copy(const char *src, char *dst, size_t cap) {
  dst[0] = '\0';
  if (!src || !src[0]) return;
  size_t len = strlen(src);
  if (len >= cap) return;
  memcpy(dst, src, len + 1);
  while (len > 1 && dst[len - 1] == '/') dst[--len] = '\0';
}

static bool is_disallowed_dir(const char *path, const char *home, const char *home_real) {
  if (!path || !path[0]) return true;
  if (strcmp(path, "/") == 0) return true;
  if (home[0] && strcmp(path, home) == 0) return true;
  if (home_real[0] && strcmp(path, home_real) == 0) return true;
  return false;
}

static char *validate_dir(const char *raw, const char *home, const char *home_real) {
  if (!raw || !raw[0]) return NULL;
  struct stat st;
  if (stat(raw, &st) != 0 || !S_ISDIR(st.st_mode)) return NULL;
  char resolved[PATH_MAX];
  if (!realpath(raw, resolved)) return NULL;
  if (is_disallowed_dir(raw, home, home_real) || is_disallowed_dir(resolved, home, home_real)) {
    return NULL;
  }
  return xstrdup(resolved);
}

static char *uri_to_dir(const char *uri, const char *home, const char *home_real) {
  if (!uri || strncmp(uri, "file://", 7) != 0) return NULL;
  const char *p = uri + 7;
  if (strncmp(p, "localhost/", 10) == 0) {
    p += 9;
  } else if (p[0] != '/') {
    return NULL;
  }
  Buf decoded;
  buf_init(&decoded);
  while (*p && *p != '?' && *p != '#') {
    if (*p == '%') {
      int hi = hex_val(p[1]);
      int lo = hex_val(p[2]);
      if (hi >= 0 && lo >= 0) {
        char ch = (char)((hi << 4) | lo);
        if (ch == '\0') {
          buf_free(&decoded);
          return NULL;
        }
        buf_putc(&decoded, ch);
        p += 3;
        continue;
      }
    }
    buf_putc(&decoded, *p);
    p++;
  }
  char *res = validate_dir(decoded.data ? decoded.data : "", home, home_real);
  buf_free(&decoded);
  return res;
}

static char *fallback_empty_dir(void) {
  char path[PATH_MAX];
  snprintf(path, sizeof(path), "/tmp/fff-agy-empty-%lu", (unsigned long)getuid());
  if (mkdir(path, 0700) == 0 || errno == EEXIST) {
    struct stat st;
    if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid()) {
      return xstrdup(path);
    }
  }
  char tmpl[] = "/tmp/fff-agy-empty-XXXXXX";
  char *mk = mkdtemp(tmpl);
  if (mk) return xstrdup(mk);
  return xstrdup("/tmp");
}

static void chdir_safe(const char *dir) {
  if (dir && chdir(dir) == 0) return;
  char *empty = fallback_empty_dir();
  if (chdir(empty) != 0) {
    if (chdir("/tmp") != 0) {
      perror("chdir");
    }
  }
  free(empty);
}

static void exec_real(const char *real_bin, char *const child_argv[]) {
  if (strchr(real_bin, '/') != NULL) {
    execv(real_bin, child_argv);
  } else {
    execvp(real_bin, child_argv);
  }
  perror(real_bin);
  _exit(127);
}

static bool jval_eq(const JVal *a, const JVal *b) {
  if (!a || !b) return a == b;
  if (a->type != b->type) return false;
  switch (a->type) {
    case J_NULL:
      return true;
    case J_BOOL:
      return a->u.b == b->u.b;
    case J_NUM:
    case J_STR:
      return strcmp(a->u.s, b->u.s) == 0;
    default:
      return false;
  }
}

static int wait_child_status(pid_t pid) {
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) return 1;
  }
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
  return 1;
}

static int spawn_stdin_forward(const char *real_bin, char *const child_argv[], const char *init_line, LineReader *lr) {
  int in_pipe[2];
  if (pipe(in_pipe) != 0) {
    perror("pipe");
    return 1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    perror("fork");
    close(in_pipe[0]);
    close(in_pipe[1]);
    return 1;
  }
  if (pid == 0) {
    close(in_pipe[1]);
    if (dup2(in_pipe[0], STDIN_FILENO) < 0) _exit(127);
    close(in_pipe[0]);
    exec_real(real_bin, child_argv);
  }
  close(in_pipe[0]);
  bool ok = true;
  if (init_line) ok = write_line(in_pipe[1], init_line);
  if (ok && lr->len > 0) {
    ok = write_all(in_pipe[1], lr->buf, lr->len);
    lr->len = 0;
  }
  if (ok && !lr->eof) {
    char tmp[8192];
    for (;;) {
      ssize_t r = read(STDIN_FILENO, tmp, sizeof(tmp));
      if (r > 0) {
        if (!write_all(in_pipe[1], tmp, (size_t)r)) break;
      } else if (r == 0) {
        break;
      } else if (errno != EINTR) {
        break;
      }
    }
  }
  close(in_pipe[1]);
  return wait_child_status(pid);
}

static char *extract_workspace_dir(const JVal *params, const char *home, const char *home_real) {
  if (!params || params->type != J_OBJ) return NULL;
  char *dir = uri_to_dir(jobj_str(params, "rootUri"), home, home_real);
  if (dir) return dir;
  const JVal *wf = jobj_get(params, "workspaceFolders");
  if (wf && wf->type == J_ARR) {
    for (size_t i = 0; i < wf->u.arr.len; i++) {
      dir = uri_to_dir(jobj_str(wf->u.arr.items[i], "uri"), home, home_real);
      if (dir) return dir;
    }
  }
  return validate_dir(jobj_str(params, "rootPath"), home, home_real);
}

static int run_roots_handshake(
    const char *real_bin,
    char *const child_argv[],
    const char *init_line,
    const JVal *init_val,
    const JVal *params,
    LineReader *lr,
    const char *home,
    const char *home_real) {
  const JVal *init_id = jobj_get(init_val, "id");
  const char *proto = jobj_str(params, "protocolVersion");
  if (!proto || !proto[0]) proto = "2025-11-25";

  Buf resp;
  buf_init(&resp);
  buf_put(&resp, "{\"jsonrpc\":\"2.0\",\"id\":");
  jwrite_val(&resp, init_id);
  buf_put(&resp, ",\"result\":{\"protocolVersion\":");
  jwrite_str(&resp, proto);
  buf_put(&resp, ",\"capabilities\":{\"tools\":{}},\"serverInfo\":{\"name\":\"fff\",\"version\":\"0.11.1\"}}}\n");
  bool wrote = write_all(STDOUT_FILENO, resp.data, resp.len);
  buf_free(&resp);
  if (!wrote) return 1;

  char **queued = NULL;
  size_t qlen = 0;
  size_t qcap = 0;
  bool sent_roots = false;
  char *dir = NULL;

  for (;;) {
    char *line = lr_read_line(lr);
    if (!line) break;
    if (!line[0]) {
      free(line);
      continue;
    }
    JVal *msg = jparse(line);
    if (!msg) {
      if (qlen == qcap) {
        qcap = qcap ? qcap * 2 : 8;
        queued = xrealloc(queued, qcap * sizeof(char *));
      }
      queued[qlen++] = line;
      continue;
    }
    const char *method = jobj_str(msg, "method");
    if (method && strcmp(method, "notifications/initialized") == 0) {
      if (!sent_roots) {
        sent_roots = true;
        static const char roots_req[] = "{\"jsonrpc\":\"2.0\",\"id\":\"fff-agy-roots\",\"method\":\"roots/list\"}\n";
        if (!write_all(STDOUT_FILENO, roots_req, sizeof(roots_req) - 1)) {
          jval_free(msg);
          free(line);
          break;
        }
      }
      jval_free(msg);
      free(line);
      continue;
    }
    if (sent_roots && !method) {
      const JVal *mid = jobj_get(msg, "id");
      if (mid && mid->type == J_STR && strcmp(mid->u.s, "fff-agy-roots") == 0) {
        const JVal *res = jobj_get(msg, "result");
        const JVal *roots = jobj_get(res, "roots");
        if (roots && roots->type == J_ARR) {
          for (size_t i = 0; i < roots->u.arr.len && !dir; i++) {
            dir = uri_to_dir(jobj_str(roots->u.arr.items[i], "uri"), home, home_real);
          }
        }
        jval_free(msg);
        free(line);
        break;
      }
    }
    jval_free(msg);
    if (qlen == qcap) {
      qcap = qcap ? qcap * 2 : 8;
      queued = xrealloc(queued, qcap * sizeof(char *));
    }
    queued[qlen++] = line;
  }

  if (!dir) dir = fallback_empty_dir();
  chdir_safe(dir);
  free(dir);

  int in_pipe[2], out_pipe[2];
  if (pipe(in_pipe) != 0) {
    perror("pipe");
    for (size_t i = 0; i < qlen; i++) free(queued[i]);
    free(queued);
    return 1;
  }
  if (pipe(out_pipe) != 0) {
    perror("pipe");
    close(in_pipe[0]);
    close(in_pipe[1]);
    for (size_t i = 0; i < qlen; i++) free(queued[i]);
    free(queued);
    return 1;
  }

  pid_t pid = fork();
  if (pid < 0) {
    perror("fork");
    close(in_pipe[0]);
    close(in_pipe[1]);
    close(out_pipe[0]);
    close(out_pipe[1]);
    for (size_t i = 0; i < qlen; i++) free(queued[i]);
    free(queued);
    return 1;
  }
  if (pid == 0) {
    close(in_pipe[1]);
    close(out_pipe[0]);
    if (dup2(in_pipe[0], STDIN_FILENO) < 0 || dup2(out_pipe[1], STDOUT_FILENO) < 0) _exit(127);
    close(in_pipe[0]);
    close(out_pipe[1]);
    exec_real(real_bin, child_argv);
  }

  close(in_pipe[0]);
  close(out_pipe[1]);

  bool in_open = write_line(in_pipe[1], init_line);
  if (!in_open) {
    close(in_pipe[1]);
    in_pipe[1] = -1;
  }

  LineReader child_lr;
  lr_init(&child_lr, out_pipe[0]);
  bool out_open = true;

  if (init_id) {
    for (;;) {
      char *cline = lr_read_line(&child_lr);
      if (!cline) {
        out_open = false;
        break;
      }
      if (!cline[0]) {
        free(cline);
        continue;
      }
      JVal *cmsg = jparse(cline);
      if (cmsg && !jobj_str(cmsg, "method") && jval_eq(jobj_get(cmsg, "id"), init_id)) {
        jval_free(cmsg);
        free(cline);
        break;
      }
      jval_free(cmsg);
      if (!write_line(STDOUT_FILENO, cline)) {
        free(cline);
        out_open = false;
        break;
      }
      free(cline);
    }
  }

  if (in_open) {
    static const char init_notif[] = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n";
    if (!write_all(in_pipe[1], init_notif, sizeof(init_notif) - 1)) in_open = false;
  }
  for (size_t i = 0; i < qlen; i++) {
    if (in_open && !write_line(in_pipe[1], queued[i])) in_open = false;
    free(queued[i]);
  }
  free(queued);

  if (in_open && lr->len > 0) {
    if (!write_all(in_pipe[1], lr->buf, lr->len)) in_open = false;
    lr->len = 0;
  }
  if (out_open && child_lr.len > 0) {
    if (!write_all(STDOUT_FILENO, child_lr.buf, child_lr.len)) out_open = false;
    child_lr.len = 0;
  }

  if (in_open && lr->eof) {
    close(in_pipe[1]);
    in_pipe[1] = -1;
    in_open = false;
  }
  if (out_open && child_lr.eof) {
    close(out_pipe[0]);
    out_pipe[0] = -1;
    out_open = false;
  }
  lr_free(&child_lr);

  if (!in_open && in_pipe[1] >= 0) {
    close(in_pipe[1]);
    in_pipe[1] = -1;
  }
  if (!out_open && out_pipe[0] >= 0) {
    close(out_pipe[0]);
    out_pipe[0] = -1;
  }

  char io_buf[8192];
  while (in_open || out_open) {
    fd_set rfds;
    FD_ZERO(&rfds);
    int maxfd = -1;
    if (in_open) {
      FD_SET(STDIN_FILENO, &rfds);
      if (STDIN_FILENO > maxfd) maxfd = STDIN_FILENO;
    }
    if (out_open) {
      FD_SET(out_pipe[0], &rfds);
      if (out_pipe[0] > maxfd) maxfd = out_pipe[0];
    }
    int src = select(maxfd + 1, &rfds, NULL, NULL, NULL);
    if (src < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (in_open && FD_ISSET(STDIN_FILENO, &rfds)) {
      ssize_t r = read(STDIN_FILENO, io_buf, sizeof(io_buf));
      if (r > 0) {
        if (!write_all(in_pipe[1], io_buf, (size_t)r)) {
          close(in_pipe[1]);
          in_pipe[1] = -1;
          in_open = false;
        }
      } else if (r == 0 || errno != EINTR) {
        close(in_pipe[1]);
        in_pipe[1] = -1;
        in_open = false;
      }
    }
    if (out_open && FD_ISSET(out_pipe[0], &rfds)) {
      ssize_t r = read(out_pipe[0], io_buf, sizeof(io_buf));
      if (r > 0) {
        if (!write_all(STDOUT_FILENO, io_buf, (size_t)r)) {
          close(out_pipe[0]);
          out_pipe[0] = -1;
          out_open = false;
        }
      } else if (r == 0 || errno != EINTR) {
        close(out_pipe[0]);
        out_pipe[0] = -1;
        out_open = false;
      }
    }
  }

  if (in_pipe[1] >= 0) close(in_pipe[1]);
  if (out_pipe[0] >= 0) close(out_pipe[0]);
  return wait_child_status(pid);
}

int main(int argc, char **argv) {
  const char *env_bin = getenv("FFF_MCP_BIN");
  const char *real_bin = NULL;
  char **child_argv = NULL;
  char **alloc_argv = NULL;

  if (argc >= 2 && argv[1][0] != '-') {
    real_bin = argv[1];
    child_argv = argv + 1;
  } else if (env_bin && env_bin[0]) {
    real_bin = env_bin;
    alloc_argv = xmalloc((size_t)(argc + 1) * sizeof(char *));
    alloc_argv[0] = (char *)env_bin;
    for (int i = 1; i < argc; i++) alloc_argv[i] = argv[i];
    alloc_argv[argc] = NULL;
    child_argv = alloc_argv;
  } else if (argc >= 2 && (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0 ||
                           strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
    alloc_argv = xmalloc((size_t)(argc + 1) * sizeof(char *));
    alloc_argv[0] = "fff-mcp";
    for (int i = 1; i < argc; i++) alloc_argv[i] = argv[i];
    alloc_argv[argc] = NULL;
    execvp("fff-mcp", alloc_argv);
    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0) {
      puts("fff-mcp-agy 0.1.0");
    } else {
      puts("usage: fff-mcp-agy <real-fff-mcp-bin> [args...]");
    }
    free(alloc_argv);
    return 0;
  } else {
    fprintf(stderr, "usage: fff-mcp-agy <real-fff-mcp-bin> [args...]\n");
    return 2;
  }

  char cwd[PATH_MAX];
  if (!getcwd(cwd, sizeof(cwd))) cwd[0] = '\0';

  const char *home_env = getenv("HOME");
  char home[PATH_MAX];
  char home_real[PATH_MAX];
  normalize_dir_copy(home_env, home, sizeof(home));
  home_real[0] = '\0';
  if (home[0] && realpath(home, home_real) == NULL) home_real[0] = '\0';

  if (!is_disallowed_dir(cwd, home, home_real)) {
    exec_real(real_bin, child_argv);
  }

  signal(SIGPIPE, SIG_IGN);

  LineReader lr;
  lr_init(&lr, STDIN_FILENO);
  char *init_line = NULL;
  for (;;) {
    init_line = lr_read_line(&lr);
    if (!init_line || init_line[0]) break;
    free(init_line);
  }

  if (!init_line) {
    char *empty = fallback_empty_dir();
    chdir_safe(empty);
    free(empty);
    lr_free(&lr);
    exec_real(real_bin, child_argv);
  }

  JVal *init_val = jparse(init_line);
  if (!init_val) {
    char *empty = fallback_empty_dir();
    chdir_safe(empty);
    free(empty);
    int rc = spawn_stdin_forward(real_bin, child_argv, init_line, &lr);
    free(init_line);
    lr_free(&lr);
    free(alloc_argv);
    return rc;
  }

  const JVal *params = jobj_get(init_val, "params");
  char *dir = extract_workspace_dir(params, home, home_real);
  int rc = 0;

  if (dir) {
    chdir_safe(dir);
    free(dir);
    rc = spawn_stdin_forward(real_bin, child_argv, init_line, &lr);
  } else {
    const JVal *caps = jobj_get(params, "capabilities");
    const JVal *roots_cap = jobj_get(caps, "roots");
    if (roots_cap && roots_cap->type == J_OBJ) {
      rc = run_roots_handshake(real_bin, child_argv, init_line, init_val, params, &lr, home, home_real);
    } else {
      char *empty = fallback_empty_dir();
      chdir_safe(empty);
      free(empty);
      rc = spawn_stdin_forward(real_bin, child_argv, init_line, &lr);
    }
  }

  jval_free(init_val);
  free(init_line);
  lr_free(&lr);
  free(alloc_argv);
  return rc;
}
