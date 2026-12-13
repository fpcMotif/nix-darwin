#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "hooklib.h"
#include <dirent.h>
#include <pthread.h>
#include <sys/time.h>
#ifdef __APPLE__
#include <sys/clonefile.h>
#endif

typedef struct {
  char **items;
  size_t len;
  size_t cap;
} StrList;

static void sl_init(StrList *l) {
  l->items = NULL;
  l->len = 0;
  l->cap = 0;
}

static void sl_push_own(StrList *l, char *s) {
  if (l->len == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 8;
    l->items = xrealloc(l->items, l->cap * sizeof(char *));
  }
  l->items[l->len++] = s;
}

static void sl_push(StrList *l, const char *s) {
  sl_push_own(l, xstrdup(s));
}

static bool sl_contains(const StrList *l, const char *s) {
  for (size_t i = 0; i < l->len; i++) {
    if (strcmp(l->items[i], s) == 0) return true;
  }
  return false;
}

static void sl_free(StrList *l) {
  for (size_t i = 0; i < l->len; i++) free(l->items[i]);
  free(l->items);
  l->items = NULL;
  l->len = 0;
  l->cap = 0;
}

static _Noreturn void usage(void) {
  fprintf(stderr,
          "agent-checkout: parallel checkouts for agents, as JJ workspaces in .jj repositories\n"
          "\n"
          "  agent-checkout create                         WorktreeCreate hook: reads {name, cwd} on stdin, prints the new path\n"
          "  agent-checkout create-many [--cwd DIR] N...   Create multiple workspaces, prints NAME<TAB>PATH per line\n"
          "  agent-checkout remove                         WorktreeRemove hook: reads {worktree_path} on stdin\n"
          "  agent-checkout remove-many PATH1 [PATH2 ...]  Remove multiple clean checkouts\n"
          "  agent-checkout land TARGET1 [TARGET2 ...]     Move commits from checkouts under @ in this JJ repository, then remove them.\n"
          "                                                Each TARGET is a JJ workspace name, a Git branch, or a checkout path.\n"
          "  agent-checkout status [--json] [--cwd DIR]    Show non-default workspaces with path, existence, unlanded commits, and changed files\n");
  exit(2);
}

static _Noreturn void die(const char *fmt, ...) {
  va_list ap;
  fprintf(stderr, "agent-checkout: ");
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc('\n', stderr);
  exit(1);
}

static void init_path(void) {
  Buf extra;
  buf_init(&extra);
#ifdef GIT_BIN_DIR
  if (GIT_BIN_DIR[0] != '\0') buf_put(&extra, GIT_BIN_DIR);
#endif
#ifdef JJ_BIN_DIR
  if (JJ_BIN_DIR[0] != '\0') {
    if (extra.len > 0) buf_putc(&extra, ':');
    buf_put(&extra, JJ_BIN_DIR);
  }
#endif
  if (extra.len == 0) {
    buf_free(&extra);
    return;
  }
  const char *cur = getenv("PATH");
  Buf np;
  buf_init(&np);
  if (cur && cur[0] != '\0') {
    buf_put(&np, cur);
    buf_putc(&np, ':');
  }
  buf_put(&np, extra.data);
  setenv("PATH", np.data, 1);
  buf_free(&np);
  buf_free(&extra);
}

static bool is_ascii_alnum(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

static void valid_name(const char *name) {
  if (!name || !is_ascii_alnum((unsigned char)name[0])) {
    die("invalid worktree name '%s'", name ? name : "");
  }
  for (const char *p = name + 1; *p; p++) {
    unsigned char c = (unsigned char)*p;
    if (!is_ascii_alnum(c) && c != '.' && c != '_' && c != '-') {
      die("invalid worktree name '%s'", name);
    }
  }
}

static bool is_dir(const char *path) {
  if (!path || path[0] == '\0') return false;
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool is_reg_file(const char *path) {
  if (!path || path[0] == '\0') return false;
  struct stat st;
  return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool path_exists_stat(const char *path) {
  if (!path || path[0] == '\0') return false;
  struct stat st;
  return stat(path, &st) == 0;
}

static bool path_exists_lstat(const char *path) {
  if (!path || path[0] == '\0') return false;
  struct stat st;
  return lstat(path, &st) == 0;
}

static char *path_join(const char *a, const char *b) {
  size_t alen = strlen(a);
  while (alen > 1 && a[alen - 1] == '/') alen--;
  Buf buf;
  buf_init(&buf);
  buf_put_n(&buf, a, alen);
  if (!(alen == 1 && a[0] == '/')) buf_putc(&buf, '/');
  buf_put(&buf, b);
  return buf_take(&buf);
}

static char *path_dirname(const char *path) {
  size_t len = strlen(path);
  while (len > 1 && path[len - 1] == '/') len--;
  while (len > 0 && path[len - 1] != '/') len--;
  while (len > 1 && path[len - 1] == '/') len--;
  if (len == 0) return xstrdup(".");
  return xstrdup_n(path, len);
}

static char *path_basename(const char *path) {
  size_t len = strlen(path);
  while (len > 1 && path[len - 1] == '/') len--;
  if (len == 1 && path[0] == '/') return xstrdup("/");
  size_t end = len;
  while (len > 0 && path[len - 1] != '/') len--;
  return xstrdup_n(path + len, end - len);
}

static char *sibling_path(const char *root, const char *name) {
  char *dir = path_dirname(root);
  char *base = path_basename(root);
  Buf b;
  buf_init(&b);
  buf_put(&b, dir);
  if (!(dir[0] == '/' && dir[1] == '\0')) buf_putc(&b, '/');
  buf_printf(&b, "%s.%s", base, name);
  free(dir);
  free(base);
  return buf_take(&b);
}

static char *resolve_realpath(const char *path) {
  return realpath(path, NULL);
}

static char *get_cwd_alloc(void) {
  size_t cap = 1024;
  for (;;) {
    char *buf = xmalloc(cap);
    if (getcwd(buf, cap) != NULL) return buf;
    free(buf);
    if (errno != ERANGE || cap > (size_t)1024 * 1024) return NULL;
    cap *= 2;
  }
}

static void trim_trailing_nl(char *s, size_t *len_opt) {
  if (!s) return;
  size_t n = len_opt ? *len_opt : strlen(s);
  while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) {
    s[--n] = '\0';
  }
  if (len_opt) *len_opt = n;
}

static size_t count_newlines(const char *s) {
  size_t c = 0;
  if (!s) return 0;
  for (const char *p = s; *p; p++) {
    if (*p == '\n') c++;
  }
  return c;
}

static int run_capture(const char *const argv[], const char *cwd, char **out_str, size_t *out_len, bool quiet_stderr) {
  int pfd[2] = { -1, -1 };
  if (out_str) {
    if (pipe(pfd) != 0) {
      *out_str = xstrdup("");
      if (out_len) *out_len = 0;
      return -1;
    }
  }
  pid_t pid = fork();
  if (pid < 0) {
    if (out_str) {
      close(pfd[0]);
      close(pfd[1]);
      *out_str = xstrdup("");
      if (out_len) *out_len = 0;
    }
    return -1;
  }
  if (pid == 0) {
    if (cwd && chdir(cwd) != 0) _exit(127);
    int dn = open("/dev/null", O_RDWR);
    if (dn >= 0) dup2(dn, STDIN_FILENO);
    if (out_str) {
      close(pfd[0]);
      if (dup2(pfd[1], STDOUT_FILENO) < 0) _exit(127);
      close(pfd[1]);
    } else if (dn >= 0) {
      dup2(dn, STDOUT_FILENO);
    }
    if (quiet_stderr && dn >= 0) dup2(dn, STDERR_FILENO);
    if (dn > 2) close(dn);
    execvp(argv[0], (char *const *)argv);
    _exit(127);
  }
  if (out_str) {
    close(pfd[1]);
    *out_str = read_fd_all(pfd[0], out_len);
    close(pfd[0]);
  }
  int st = 0;
  while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
  return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

static int run_to_stderr(const char *const argv[], const char *cwd) {
  pid_t pid = fork();
  if (pid < 0) return -1;
  if (pid == 0) {
    if (cwd && chdir(cwd) != 0) _exit(127);
    int dn = open("/dev/null", O_RDWR);
    if (dn >= 0) {
      dup2(dn, STDIN_FILENO);
      if (dn > 2) close(dn);
    }
    dup2(STDERR_FILENO, STDOUT_FILENO);
    execvp(argv[0], (char *const *)argv);
    _exit(127);
  }
  int st = 0;
  while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
  return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

static void must_run_to_stderr(const char *const argv[], const char *cwd) {
  int rc = run_to_stderr(argv, cwd);
  if (rc != 0) exit(rc > 0 ? rc : 1);
}

static char *must_run_capture(const char *const argv[], const char *cwd, size_t *out_len, bool quiet_stderr) {
  char *out = NULL;
  int rc = run_capture(argv, cwd, &out, out_len, quiet_stderr);
  if (rc != 0) {
    free(out);
    exit(rc > 0 ? rc : 1);
  }
  return out;
}

static void must_run_quiet_stdout(const char *const argv[], const char *cwd, bool quiet_stderr) {
  int rc = run_capture(argv, cwd, NULL, NULL, quiet_stderr);
  if (rc != 0) exit(rc > 0 ? rc : 1);
}

static bool has_in_path(const char *cmd) {
  if (!cmd || cmd[0] == '\0') return false;
  if (strchr(cmd, '/') != NULL) return access(cmd, X_OK) == 0 && !is_dir(cmd);
  const char *path_env = getenv("PATH");
  if (!path_env) return false;
  const char *p = path_env;
  for (;;) {
    const char *colon = strchr(p, ':');
    size_t len = colon ? (size_t)(colon - p) : strlen(p);
    Buf b;
    buf_init(&b);
    if (len == 0) {
      buf_putc(&b, '.');
    } else {
      buf_put_n(&b, p, len);
    }
    if (b.data[b.len - 1] != '/') buf_putc(&b, '/');
    buf_put(&b, cmd);
    bool ok = access(b.data, X_OK) == 0 && !is_dir(b.data);
    buf_free(&b);
    if (ok) return true;
    if (!colon) break;
    p = colon + 1;
  }
  return false;
}

static bool ensure_parent_dir(const char *path) {
  const char *slash = strrchr(path, '/');
  if (!slash || slash == path) return true;
  char *parent = xstrdup_n(path, (size_t)(slash - path));
  bool ok = mkdir_p(parent);
  free(parent);
  return ok;
}

static bool rm_rf_native(const char *path) {
  struct stat st;
  if (lstat(path, &st) != 0) return errno == ENOENT;
  if (!S_ISDIR(st.st_mode)) {
    return unlink(path) == 0 || errno == ENOENT;
  }
  DIR *d = opendir(path);
  if (!d && (errno == EACCES || errno == EPERM)) {
    chmod(path, 0700);
    d = opendir(path);
  }
  if (!d) return errno == ENOENT;
  StrList children;
  sl_init(&children);
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
    sl_push_own(&children, path_join(path, ent->d_name));
  }
  closedir(d);
  bool ok = true;
  for (size_t i = 0; i < children.len; i++) {
    if (!rm_rf_native(children.items[i])) ok = false;
  }
  sl_free(&children);
  if (rmdir(path) != 0 && errno != ENOENT) {
    chmod(path, 0700);
    if (rmdir(path) != 0 && errno != ENOENT) ok = false;
  }
  return ok;
}

typedef struct {
  char **paths;
  size_t count;
  size_t next;
  pthread_mutex_t mu;
  pthread_t threads[8];
  size_t nthreads;
  bool active;
} RmPool;

static void *rm_worker(void *arg) {
  RmPool *pool = arg;
  for (;;) {
    pthread_mutex_lock(&pool->mu);
    size_t idx = pool->next;
    if (idx < pool->count) pool->next++;
    pthread_mutex_unlock(&pool->mu);
    if (idx >= pool->count) break;
    rm_rf_native(pool->paths[idx]);
  }
  return NULL;
}

static void rm_async_start(RmPool *pool, char **paths, size_t count) {
  memset(pool, 0, sizeof(*pool));
  pool->paths = paths;
  pool->count = count;
  if (count == 0) return;
  if (count == 1) {
    rm_rf_native(paths[0]);
    return;
  }
  pthread_mutex_init(&pool->mu, NULL);
  pool->nthreads = count < 8 ? count : 8;
  pool->active = true;
  for (size_t i = 0; i < pool->nthreads; i++) {
    if (pthread_create(&pool->threads[i], NULL, rm_worker, pool) != 0) {
      pool->nthreads = i;
      break;
    }
  }
  if (pool->nthreads == 0) {
    pool->active = false;
    pthread_mutex_destroy(&pool->mu);
    for (size_t i = 0; i < count; i++) rm_rf_native(paths[i]);
  }
}

static void rm_async_wait(RmPool *pool) {
  if (!pool->active) return;
  for (size_t i = 0; i < pool->nthreads; i++) {
    pthread_join(pool->threads[i], NULL);
  }
  pthread_mutex_destroy(&pool->mu);
  pool->active = false;
}

static void rm_many_parallel(char **paths, size_t count) {
  RmPool pool;
  rm_async_start(&pool, paths, count);
  rm_async_wait(&pool);
}

static bool copy_fallback(const char *src, const char *dst) {
  struct stat st;
  if (lstat(src, &st) != 0) return false;
  if (S_ISLNK(st.st_mode)) {
    size_t cap = st.st_size > 0 ? (size_t)st.st_size + 1 : 4096;
    for (;;) {
      char *target = xmalloc(cap);
      ssize_t n = readlink(src, target, cap - 1);
      if (n < 0) {
        free(target);
        return false;
      }
      if ((size_t)n < cap - 1) {
        target[n] = '\0';
        bool ok = symlink(target, dst) == 0;
        free(target);
        return ok;
      }
      free(target);
      cap *= 2;
    }
  } else if (S_ISDIR(st.st_mode)) {
    if (mkdir(dst, 0755) != 0) return false;
    DIR *d = opendir(src);
    if (!d) return false;
    StrList entries;
    sl_init(&entries);
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
      if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
      sl_push(&entries, ent->d_name);
    }
    closedir(d);
    bool ok = true;
    for (size_t i = 0; i < entries.len; i++) {
      char *cs = path_join(src, entries.items[i]);
      char *cd = path_join(dst, entries.items[i]);
      if (!copy_fallback(cs, cd)) ok = false;
      free(cs);
      free(cd);
      if (!ok) break;
    }
    sl_free(&entries);
    if (ok) chmod(dst, st.st_mode & 07777);
    return ok;
  } else if (S_ISREG(st.st_mode)) {
    int in = open(src, O_RDONLY);
    if (in < 0) return false;
    int out = open(dst, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (out < 0) {
      close(in);
      return false;
    }
    char *buf = xmalloc(65536);
    bool ok = true;
    for (;;) {
      ssize_t r = read(in, buf, 65536);
      if (r == 0) break;
      if (r < 0) {
        if (errno == EINTR) continue;
        ok = false;
        break;
      }
      ssize_t off = 0;
      while (off < r) {
        ssize_t w = write(out, buf + off, (size_t)(r - off));
        if (w < 0) {
          if (errno == EINTR) continue;
          ok = false;
          break;
        }
        off += w;
      }
      if (!ok) break;
    }
    free(buf);
    if (ok && fchmod(out, st.st_mode & 07777) != 0) ok = false;
    close(in);
    if (close(out) != 0) ok = false;
    return ok;
  }
  return false;
}

static bool copy_tree_or_file(const char *src, const char *dst) {
  if (!ensure_parent_dir(dst)) return false;
#ifdef __APPLE__
  if (clonefile(src, dst, CLONE_NOFOLLOW) == 0) return true;
  if (errno != EEXIST && path_exists_lstat(dst)) rm_rf_native(dst);
#endif
  return copy_fallback(src, dst);
}

typedef struct {
  StrList symlink_dirs;
  StrList include_files;
  char *base_auto_track;
  bool base_auto_track_read;
} IgnoreConfig;

static void ignore_config_init(IgnoreConfig *cfg) {
  sl_init(&cfg->symlink_dirs);
  sl_init(&cfg->include_files);
  cfg->base_auto_track = NULL;
  cfg->base_auto_track_read = false;
}

static void ignore_config_free(IgnoreConfig *cfg) {
  sl_free(&cfg->symlink_dirs);
  sl_free(&cfg->include_files);
  free(cfg->base_auto_track);
  cfg->base_auto_track = NULL;
  cfg->base_auto_track_read = false;
}

static char *read_base_auto_track(const char *repo) {
  const char *argv[] = { "jj", "-R", repo, "--ignore-working-copy", "config", "get", "snapshot.auto-track", NULL };
  char *out = NULL;
  size_t len = 0;
  int rc = run_capture(argv, NULL, &out, &len, true);
  if (rc == 0) {
    trim_trailing_nl(out, &len);
    return out;
  }
  free(out);
  return xstrdup("all()");
}

static void read_ignored_config(IgnoreConfig *cfg, const char *src) {
  ignore_config_init(cfg);
  char *settings_path = NULL;
  if (env_nonempty("CLAUDE_SETTINGS")) {
    settings_path = xstrdup(getenv("CLAUDE_SETTINGS"));
  } else if (env_nonempty("HOME")) {
    settings_path = path_join(getenv("HOME"), ".claude/settings.json");
  }
  if (settings_path && is_reg_file(settings_path)) {
    size_t slen = 0;
    char *raw = read_file_all(settings_path, &slen);
    if (raw) {
      JVal *root_j = jparse(raw);
      if (root_j && root_j->type == J_OBJ) {
        const JVal *wt = jobj_get(root_j, "worktree");
        const JVal *dirs = (wt && wt->type == J_OBJ) ? jobj_get(wt, "symlinkDirectories") : NULL;
        if (dirs && dirs->type == J_ARR) {
          for (size_t i = 0; i < dirs->u.arr.len; i++) {
            const JVal *item = dirs->u.arr.items[i];
            if (item && item->type == J_STR && item->u.s[0] != '\0') {
              char *full = path_join(src, item->u.s);
              if (path_exists_stat(full)) sl_push(&cfg->symlink_dirs, item->u.s);
              free(full);
            }
          }
        }
      }
      jval_free(root_j);
      free(raw);
    }
  }
  free(settings_path);

  char *inc_path = path_join(src, ".worktreeinclude");
  bool has_inc = is_reg_file(inc_path);
  free(inc_path);
  if (has_inc) {
    const char *rev_argv[] = { "git", "-C", src, "rev-parse", "--git-dir", NULL };
    if (run_capture(rev_argv, NULL, NULL, NULL, true) == 0) {
      const char *ls_argv[] = {
        "git", "-C", src, "ls-files", "-z", "--others", "--ignored", "--exclude-from=.worktreeinclude", NULL
      };
      char *out = NULL;
      size_t out_len = 0;
      run_capture(ls_argv, NULL, &out, &out_len, false);
      size_t pos = 0;
      while (pos < out_len) {
        size_t slen = strlen(out + pos);
        if (slen > 0) sl_push(&cfg->include_files, out + pos);
        pos += slen + 1;
      }
      free(out);
    }
  }
}

static bool apply_ignored_files(const IgnoreConfig *cfg, const char *src, const char *dst, bool is_jj) {
  StrList linked;
  sl_init(&linked);
  for (size_t i = 0; i < cfg->symlink_dirs.len; i++) {
    const char *dir = cfg->symlink_dirs.items[i];
    char *dst_dir = path_join(dst, dir);
    if (path_exists_stat(dst_dir) || path_exists_lstat(dst_dir)) {
      free(dst_dir);
      continue;
    }
    if (!ensure_parent_dir(dst_dir)) {
      free(dst_dir);
      sl_free(&linked);
      return false;
    }
    char *src_dir = path_join(src, dir);
    bool ok = symlink(src_dir, dst_dir) == 0;
    free(src_dir);
    free(dst_dir);
    if (!ok) {
      sl_free(&linked);
      return false;
    }
    sl_push(&linked, dir);
  }

  if (linked.len > 0 && is_jj) {
    char *local_base = NULL;
    const char *base_track = cfg->base_auto_track_read ? cfg->base_auto_track : NULL;
    if (!base_track) {
      local_base = read_base_auto_track(dst);
      base_track = local_base;
    }
    Buf track;
    buf_init(&track);
    buf_putc(&track, '\'');
    buf_put(&track, base_track);
    for (size_t i = 0; i < linked.len; i++) {
      buf_printf(&track, " ~ root:\"%s\"", linked.items[i]);
    }
    buf_putc(&track, '\'');
    const char *cfg_argv[] = {
      "jj", "-R", dst, "--ignore-working-copy", "config", "set", "--workspace", "snapshot.auto-track", track.data, NULL
    };
    int rc = run_to_stderr(cfg_argv, NULL);
    buf_free(&track);
    free(local_base);
    if (rc != 0) {
      sl_free(&linked);
      return false;
    }
  }
  sl_free(&linked);

  for (size_t i = 0; i < cfg->include_files.len; i++) {
    const char *file = cfg->include_files.items[i];
    char *dst_file = path_join(dst, file);
    if (path_exists_stat(dst_file) || path_exists_lstat(dst_file)) {
      free(dst_file);
      continue;
    }
    char *src_file = path_join(src, file);
    bool ok = copy_tree_or_file(src_file, dst_file);
    free(src_file);
    free(dst_file);
    if (!ok) return false;
  }
  return true;
}

static char *base_revset(const char *name) {
  Buf b;
  buf_init(&b);
  buf_printf(&b, "description(exact:\"agent-base: %s\\n\") & mutable()", name);
  return buf_take(&b);
}

static bool jj_at_is_clean(const char *root) {
  const char *argv[] = { "jj", "-R", root, "log", "--no-graph", "-r", "@", "-T", "empty && parents.len() == 1", NULL };
  char *out = NULL;
  size_t len = 0;
  int rc = run_capture(argv, NULL, &out, &len, true);
  trim_trailing_nl(out, &len);
  bool clean = (rc == 0 && strcmp(out, "true") == 0);
  free(out);
  return clean;
}

static void create_jj_workspace(const char *root, const char *name, const char *path, bool clean, bool sparse_empty) {
  const char *argv[16];
  size_t idx = 0;
  if (clean) {
    argv[idx++] = "jj";
    argv[idx++] = "-R";
    argv[idx++] = root;
    argv[idx++] = "workspace";
    argv[idx++] = "add";
    if (sparse_empty) {
      argv[idx++] = "--sparse-patterns";
      argv[idx++] = "empty";
    }
    argv[idx++] = "--name";
    argv[idx++] = name;
    argv[idx++] = "-r";
    argv[idx++] = "@-";
    argv[idx++] = path;
    argv[idx++] = NULL;
    must_run_to_stderr(argv, NULL);
    return;
  }
  char *base = base_revset(name);
  Buf msg;
  buf_init(&msg);
  buf_printf(&msg, "agent-base: %s", name);
  const char *new_argv[] = {
    "jj", "-R", root, "--ignore-working-copy", "new", "--no-edit", "-m", msg.data, "@-", NULL
  };
  must_run_to_stderr(new_argv, NULL);
  buf_free(&msg);

  const char *res_argv[] = {
    "jj", "-R", root, "--ignore-working-copy", "restore", "--from", "@", "--into", base, NULL
  };
  must_run_to_stderr(res_argv, NULL);

  argv[idx++] = "jj";
  argv[idx++] = "-R";
  argv[idx++] = root;
  argv[idx++] = "workspace";
  argv[idx++] = "add";
  if (sparse_empty) {
    argv[idx++] = "--sparse-patterns";
    argv[idx++] = "empty";
  }
  argv[idx++] = "--name";
  argv[idx++] = name;
  argv[idx++] = "-r";
  argv[idx++] = base;
  argv[idx++] = path;
  argv[idx++] = NULL;
  must_run_to_stderr(argv, NULL);
  free(base);
}

static char *create_git_worktree(const char *root, const char *name) {
  if (has_in_path("wt")) {
    const char *argv[] = { "wt", "switch", "--create", name, "--base", "HEAD", "--no-cd", "--format", "json", NULL };
    size_t len = 0;
    char *out = must_run_capture(argv, root, &len, false);
    JVal *v = jparse(out);
    free(out);
    const char *p = (v && v->type == J_OBJ) ? jobj_str(v, "path") : NULL;
    if (!p || p[0] == '\0') {
      jval_free(v);
      exit(1);
    }
    char *res = xstrdup(p);
    jval_free(v);
    return res;
  }
  char *path = sibling_path(root, name);
  const char *argv[] = { "git", "-C", root, "worktree", "add", "-b", name, path, "HEAD", NULL };
  must_run_to_stderr(argv, NULL);
  return path;
}

static char *detect_jj_root(const char *cwd) {
  const char *argv[] = { "jj", "-R", cwd, "root", NULL };
  char *out = NULL;
  size_t len = 0;
  int rc = run_capture(argv, NULL, &out, &len, true);
  if (rc == 0) {
    trim_trailing_nl(out, &len);
    if (len > 0) return out;
  }
  free(out);
  return NULL;
}

static char *detect_git_root(const char *cwd) {
  const char *argv[] = { "git", "-C", cwd, "rev-parse", "--show-toplevel", NULL };
  char *out = NULL;
  size_t len = 0;
  int rc = run_capture(argv, NULL, &out, &len, true);
  if (rc == 0) {
    trim_trailing_nl(out, &len);
    if (len > 0) return out;
  }
  free(out);
  return NULL;
}

static void cmd_create(void) {
  size_t in_len = 0;
  char *input = read_fd_all(STDIN_FILENO, &in_len);
  JVal *j = jparse(input);
  free(input);
  if (!j || j->type != J_OBJ) {
    jval_free(j);
    die("invalid JSON input");
  }
  const char *j_name = jobj_str(j, "name");
  const char *j_cwd = jobj_str(j, "cwd");
  char *name = xstrdup(j_name ? j_name : "");
  char *cwd = xstrdup(j_cwd ? j_cwd : "");
  jval_free(j);

  valid_name(name);
  if (!is_dir(cwd)) die("cwd '%s' is not a directory", cwd);

  bool is_jj = false;
  char *root = detect_jj_root(cwd);
  char *path = NULL;
  if (root) {
    is_jj = true;
    path = sibling_path(root, name);
    if (path_exists_stat(path) || path_exists_lstat(path)) die("%s already exists", path);
    bool clean = jj_at_is_clean(root);
    create_jj_workspace(root, name, path, clean, false);
  } else {
    root = detect_git_root(cwd);
    if (!root) die("'%s' is not inside a JJ or Git repository", cwd);
    path = create_git_worktree(root, name);
  }

  if (!is_dir(path)) die("checkout '%s' was not created", path);

  IgnoreConfig cfg;
  read_ignored_config(&cfg, root);
  if (!apply_ignored_files(&cfg, root, path, is_jj)) exit(1);
  ignore_config_free(&cfg);

  printf("%s\n", path);
  free(path);
  free(root);
  free(cwd);
  free(name);
}

typedef struct {
  const IgnoreConfig *cfg;
  const char *root;
  char **paths;
  bool *ok;
  size_t count;
  size_t next;
  bool sparse_empty;
  bool need_apply;
  bool is_jj;
  pthread_mutex_t mu;
} InitPool;

static void *init_worker(void *arg) {
  InitPool *pool = arg;
  for (;;) {
    pthread_mutex_lock(&pool->mu);
    size_t idx = pool->next;
    if (idx < pool->count) pool->next++;
    pthread_mutex_unlock(&pool->mu);
    if (idx >= pool->count) break;
    bool ok = true;
    const char *p = pool->paths[idx];
    if (pool->sparse_empty) {
      const char *argv[] = { "jj", "-R", p, "sparse", "reset", NULL };
      if (run_to_stderr(argv, NULL) != 0) ok = false;
    }
    if (ok && pool->need_apply) {
      if (!apply_ignored_files(pool->cfg, pool->root, p, pool->is_jj)) ok = false;
    }
    pool->ok[idx] = ok;
  }
  return NULL;
}

static bool run_init_parallel(const IgnoreConfig *cfg, const char *root, char **paths, size_t count, bool sparse_empty, bool need_apply, bool is_jj) {
  if (count == 0 || (!sparse_empty && !need_apply)) return true;
  InitPool pool;
  memset(&pool, 0, sizeof(pool));
  pool.cfg = cfg;
  pool.root = root;
  pool.paths = paths;
  pool.count = count;
  pool.sparse_empty = sparse_empty;
  pool.need_apply = need_apply;
  pool.is_jj = is_jj;
  pool.ok = xmalloc(count * sizeof(bool));
  for (size_t i = 0; i < count; i++) pool.ok[i] = false;
  pthread_mutex_init(&pool.mu, NULL);

  size_t nthreads = count < 8 ? count : 8;
  pthread_t threads[8];
  size_t created = 0;
  for (size_t i = 0; i < nthreads; i++) {
    if (pthread_create(&threads[i], NULL, init_worker, &pool) != 0) break;
    created++;
  }
  if (created == 0) init_worker(&pool);
  for (size_t i = 0; i < created; i++) pthread_join(threads[i], NULL);
  pthread_mutex_destroy(&pool.mu);

  bool all_ok = true;
  for (size_t i = 0; i < count; i++) {
    if (!pool.ok[i]) all_ok = false;
  }
  free(pool.ok);
  return all_ok;
}

static void cmd_create_many(int argc, char **argv) {
  char *cwd = get_cwd_alloc();
  if (!cwd) die("cannot determine current working directory");
  StrList names;
  sl_init(&names);

  int i = 0;
  while (i < argc) {
    const char *arg = argv[i];
    if (strcmp(arg, "--cwd") == 0) {
      if (i + 1 >= argc) usage();
      free(cwd);
      cwd = xstrdup(argv[i + 1]);
      i += 2;
    } else if (strncmp(arg, "--cwd=", 6) == 0) {
      free(cwd);
      cwd = xstrdup(arg + 6);
      i += 1;
    } else if (strcmp(arg, "--") == 0) {
      i++;
      while (i < argc) sl_push(&names, argv[i++]);
    } else if (arg[0] == '-') {
      usage();
    } else {
      sl_push(&names, arg);
      i++;
    }
  }

  if (names.len == 0) usage();
  if (!is_dir(cwd)) die("cwd '%s' is not a directory", cwd);

  for (size_t k = 0; k < names.len; k++) {
    valid_name(names.items[k]);
    for (size_t j = 0; j < k; j++) {
      if (strcmp(names.items[j], names.items[k]) == 0) {
        die("duplicate worktree name '%s'", names.items[k]);
      }
    }
  }

  char *root = detect_jj_root(cwd);
  if (root) {
    StrList paths;
    sl_init(&paths);
    for (size_t k = 0; k < names.len; k++) {
      char *p = sibling_path(root, names.items[k]);
      if (path_exists_stat(p) || path_exists_lstat(p)) die("%s already exists", p);
      sl_push_own(&paths, p);
    }
    bool clean = jj_at_is_clean(root);
    bool sparse_empty = false;
    if (names.len > 1) {
      const char *sp_argv[] = { "jj", "-R", root, "--ignore-working-copy", "sparse", "list", NULL };
      char *sp_out = NULL;
      size_t sp_len = 0;
      if (run_capture(sp_argv, NULL, &sp_out, &sp_len, true) == 0) {
        trim_trailing_nl(sp_out, &sp_len);
        if (strcmp(sp_out, ".") == 0) sparse_empty = true;
      }
      free(sp_out);
    }

    IgnoreConfig cfg;
    read_ignored_config(&cfg, root);
    bool need_apply = false;
    if (cfg.symlink_dirs.len > 0) {
      cfg.base_auto_track = read_base_auto_track(root);
      cfg.base_auto_track_read = true;
      need_apply = true;
    } else if (cfg.include_files.len > 0) {
      need_apply = true;
    }

    for (size_t k = 0; k < names.len; k++) {
      create_jj_workspace(root, names.items[k], paths.items[k], clean, sparse_empty);
      if (!is_dir(paths.items[k])) die("checkout '%s' was not created", paths.items[k]);
    }

    if (!run_init_parallel(&cfg, root, paths.items, paths.len, sparse_empty, need_apply, true)) {
      die("failed to initialize workspace");
    }

    for (size_t k = 0; k < names.len; k++) {
      printf("%s\t%s\n", names.items[k], paths.items[k]);
    }
    ignore_config_free(&cfg);
    sl_free(&paths);
    free(root);
  } else {
    root = detect_git_root(cwd);
    if (!root) die("'%s' is not inside a JJ or Git repository", cwd);
    IgnoreConfig cfg;
    read_ignored_config(&cfg, root);
    bool need_apply = (cfg.symlink_dirs.len > 0 || cfg.include_files.len > 0);
    StrList paths;
    sl_init(&paths);
    for (size_t k = 0; k < names.len; k++) {
      char *p = create_git_worktree(root, names.items[k]);
      if (!is_dir(p)) die("checkout '%s' was not created", p);
      sl_push_own(&paths, p);
    }
    if (!run_init_parallel(&cfg, root, paths.items, paths.len, false, need_apply, false)) {
      die("failed to initialize ignored files in worktree");
    }
    for (size_t k = 0; k < names.len; k++) {
      printf("%s\t%s\n", names.items[k], paths.items[k]);
    }
    ignore_config_free(&cfg);
    sl_free(&paths);
    free(root);
  }

  sl_free(&names);
  free(cwd);
}

static char *workspace_name_at(const char *path) {
  if (!is_dir(path)) return NULL;
  const char *ws_argv[] = {
    "jj", "-R", path, "workspace", "list", "-T", "if(target.current_working_copy(), name ++ \"\\n\", \"\")", NULL
  };
  char *name = NULL;
  size_t len = 0;
  if (run_capture(ws_argv, NULL, &name, &len, true) != 0) {
    free(name);
    return NULL;
  }
  trim_trailing_nl(name, &len);
  if (len == 0 || strchr(name, '\n') != NULL) {
    free(name);
    return NULL;
  }
  const char *root_argv[] = { "jj", "-R", path, "workspace", "root", "--name", name, NULL };
  char *ws_root = NULL;
  size_t rlen = 0;
  if (run_capture(root_argv, NULL, &ws_root, &rlen, true) != 0) {
    free(ws_root);
    free(name);
    return NULL;
  }
  trim_trailing_nl(ws_root, &rlen);
  char *norm = resolve_realpath(path);
  bool match = (strcmp(ws_root, path) == 0) || (norm && strcmp(ws_root, norm) == 0);
  free(norm);
  free(ws_root);
  if (!match) {
    free(name);
    return NULL;
  }
  return name;
}

static void list_base_names(const char *repo, bool ignore_wc, StrList *out) {
  sl_init(out);
  const char *argv[16];
  size_t idx = 0;
  argv[idx++] = "jj";
  argv[idx++] = "-R";
  argv[idx++] = repo;
  if (ignore_wc) argv[idx++] = "--ignore-working-copy";
  argv[idx++] = "log";
  argv[idx++] = "--no-graph";
  argv[idx++] = "-r";
  argv[idx++] = "description(substring:\"agent-base: \") & mutable()";
  argv[idx++] = "-T";
  argv[idx++] = "if(description.lines().len() == 1, description.first_line() ++ \"\\n\", \"\")";
  argv[idx++] = NULL;

  char *raw = NULL;
  size_t len = 0;
  if (run_capture(argv, NULL, &raw, &len, true) == 0 && len > 0) {
    const char *p = raw;
    while (*p) {
      const char *nl = strchr(p, '\n');
      size_t llen = nl ? (size_t)(nl - p) : strlen(p);
      if (llen > 0) sl_push_own(out, xstrdup_n(p, llen));
      if (!nl) break;
      p = nl + 1;
    }
  }
  free(raw);
}

static bool has_base_in_list(const StrList *base_lines, const char *name) {
  Buf needle;
  buf_init(&needle);
  buf_printf(&needle, "agent-base: %s", name);
  bool found = sl_contains(base_lines, needle.data);
  buf_free(&needle);
  return found;
}

static bool base_exists(const char *repo, const char *name) {
  char *base = base_revset(name);
  const char *argv[] = { "jj", "-R", repo, "log", "--no-graph", "-r", base, "-T", "\"x\"", NULL };
  char *out = NULL;
  size_t len = 0;
  int rc = run_capture(argv, NULL, &out, &len, true);
  bool hit = (rc == 0 && len > 0);
  free(out);
  free(base);
  return hit;
}

static char *workspace_work(const char *name, const char *against, bool has_base) {
  Buf b;
  buf_init(&b);
  if (has_base) {
    char *base = base_revset(name);
    buf_printf(&b, "(%s)::\"%s\"@ ~ (%s) ~ empty()", base, name, base);
    free(base);
  } else {
    buf_printf(&b, "(::\"%s\"@ ~ ::(%s)) ~ empty()", name, against);
  }
  return buf_take(&b);
}

static char *abandon_revset_for(const char *name) {
  char *base = base_revset(name);
  Buf b;
  buf_init(&b);
  buf_printf(&b, "(%s)::", base);
  free(base);
  return buf_take(&b);
}

static char *jj_default_root(const char *path) {
  const char *argv[] = { "jj", "-R", path, "workspace", "root", "--name", "default", NULL };
  char *out = NULL;
  size_t len = 0;
  if (run_capture(argv, NULL, &out, &len, true) == 0) {
    trim_trailing_nl(out, &len);
    if (len > 0) return out;
  }
  free(out);
  return xstrdup(path);
}

static char *git_common_repo(const char *path) {
  const char *argv[] = { "git", "-C", path, "rev-parse", "--path-format=absolute", "--git-common-dir", NULL };
  size_t len = 0;
  char *out = must_run_capture(argv, NULL, &len, false);
  trim_trailing_nl(out, &len);
  char *repo = path_dirname(out);
  free(out);
  return repo;
}

static char *git_current_branch(const char *path) {
  const char *argv[] = { "git", "-C", path, "branch", "--show-current", NULL };
  size_t len = 0;
  char *out = must_run_capture(argv, NULL, &len, false);
  trim_trailing_nl(out, &len);
  return out;
}

static void remove_git_worktree_and_branch(const char *repo, const char *path, const char *branch) {
  const char *rm_argv[] = { "git", "-C", repo, "worktree", "remove", path, NULL };
  must_run_to_stderr(rm_argv, NULL);
  if (branch && branch[0] != '\0') {
    const char *br_argv[] = { "git", "-C", repo, "branch", "-d", branch, NULL };
    if (run_to_stderr(br_argv, NULL) != 0) {
      fprintf(stderr, "agent-checkout: kept branch %s, which has unmerged commits\n", branch);
    }
  }
}

static void cmd_remove(void) {
  size_t in_len = 0;
  char *input = read_fd_all(STDIN_FILENO, &in_len);
  JVal *j = jparse(input);
  free(input);
  if (!j || j->type != J_OBJ) {
    jval_free(j);
    exit(1);
  }
  const char *jp = jobj_str(j, "worktree_path");
  char *path = xstrdup(jp ? jp : "");
  jval_free(j);

  if (!is_dir(path)) {
    free(path);
    return;
  }

  char *name = workspace_name_at(path);
  if (name) {
    const char *st_argv[] = { "jj", "-R", path, "status", NULL };
    must_run_quiet_stdout(st_argv, NULL, false);

    char *repo = jj_default_root(path);
    bool has_base = base_exists(repo, name);
    Buf against;
    buf_init(&against);
    buf_printf(&against, "working_copies() ~ \"%s\"@", name);
    char *revs = workspace_work(name, against.data, has_base);
    buf_free(&against);

    const char *log_argv[] = { "jj", "-R", repo, "log", "--no-graph", "-r", revs, "-T", "\"x\\n\"", NULL };
    char *log_out = must_run_capture(log_argv, NULL, NULL, false);
    size_t count = count_newlines(log_out);
    free(log_out);
    free(revs);
    if (count != 0) {
      die("workspace '%s' holds %zu unlanded commits; run 'agent-checkout land %s' in the main workspace", name, count, name);
    }

    const char *fg_argv[] = { "jj", "-R", repo, "workspace", "forget", name, NULL };
    must_run_to_stderr(fg_argv, NULL);
    if (has_base) {
      char *ab = abandon_revset_for(name);
      const char *ab_argv[] = { "jj", "-R", repo, "abandon", ab, NULL };
      must_run_to_stderr(ab_argv, NULL);
      free(ab);
    }
    if (!rm_rf_native(path)) exit(1);
    free(repo);
    free(name);
  } else {
    char *repo = git_common_repo(path);
    char *branch = git_current_branch(path);
    remove_git_worktree_and_branch(repo, path, branch);
    free(branch);
    free(repo);
  }
  free(path);
}

static void cmd_remove_many(int argc, char **argv) {
  if (argc <= 0) usage();

  StrList jj_names, jj_paths, jj_revs, abandon_revs;
  StrList git_paths, git_repos, git_branches, rm_paths;
  sl_init(&jj_names);
  sl_init(&jj_paths);
  sl_init(&jj_revs);
  sl_init(&abandon_revs);
  sl_init(&git_paths);
  sl_init(&git_repos);
  sl_init(&git_branches);
  sl_init(&rm_paths);

  char *jj_repo = NULL;

  for (int i = 0; i < argc; i++) {
    const char *path = argv[i];
    if (!is_dir(path)) continue;
    char *name = workspace_name_at(path);
    if (name) {
      if (sl_contains(&jj_names, name)) {
        free(name);
        continue;
      }
      const char *st_argv[] = { "jj", "-R", path, "status", NULL };
      must_run_quiet_stdout(st_argv, NULL, false);
      if (!jj_repo) jj_repo = jj_default_root(path);
      sl_push_own(&jj_names, name);
      sl_push(&jj_paths, path);
    } else {
      char *norm = resolve_realpath(path);
      if (!norm) exit(1);
      if (sl_contains(&git_paths, norm)) {
        free(norm);
        continue;
      }
      char *repo = git_common_repo(norm);
      char *branch = git_current_branch(norm);
      sl_push_own(&git_paths, norm);
      sl_push_own(&git_repos, repo);
      sl_push_own(&git_branches, branch);
    }
  }

  if (jj_names.len > 0) {
    StrList base_lines;
    list_base_names(jj_repo, false, &base_lines);
    Buf all_revs;
    buf_init(&all_revs);
    for (size_t i = 0; i < jj_names.len; i++) {
      const char *name = jj_names.items[i];
      bool has_base = false;
      if (has_base_in_list(&base_lines, name) && base_exists(jj_repo, name)) {
        has_base = true;
        sl_push_own(&abandon_revs, abandon_revset_for(name));
      }
      Buf against;
      buf_init(&against);
      buf_printf(&against, "working_copies() ~ \"%s\"@", name);
      char *revs = workspace_work(name, against.data, has_base);
      buf_free(&against);
      if (all_revs.len > 0) buf_put(&all_revs, " | ");
      buf_printf(&all_revs, "(%s)", revs);
      sl_push_own(&jj_revs, revs);
    }
    sl_free(&base_lines);

    const char *any_argv[] = { "jj", "-R", jj_repo, "log", "--no-graph", "-r", all_revs.data, "-T", "\"x\"", NULL };
    char *any_out = must_run_capture(any_argv, NULL, NULL, false);
    bool has_any = strchr(any_out, 'x') != NULL;
    free(any_out);
    buf_free(&all_revs);

    if (has_any) {
      for (size_t i = 0; i < jj_names.len; i++) {
        const char *one_argv[] = {
          "jj", "-R", jj_repo, "log", "--no-graph", "-r", jj_revs.items[i], "-T", "\"x\\n\"", NULL
        };
        char *one_out = must_run_capture(one_argv, NULL, NULL, false);
        size_t count = count_newlines(one_out);
        free(one_out);
        if (count != 0) {
          die("workspace '%s' holds %zu unlanded commits; run 'agent-checkout land %s' in the main workspace",
              jj_names.items[i], count, jj_names.items[i]);
        }
      }
    }

    const char **fg_argv = xmalloc((jj_names.len + 6) * sizeof(char *));
    size_t idx = 0;
    fg_argv[idx++] = "jj";
    fg_argv[idx++] = "-R";
    fg_argv[idx++] = jj_repo;
    fg_argv[idx++] = "workspace";
    fg_argv[idx++] = "forget";
    for (size_t i = 0; i < jj_names.len; i++) fg_argv[idx++] = jj_names.items[i];
    fg_argv[idx++] = NULL;
    must_run_to_stderr(fg_argv, NULL);
    free(fg_argv);

    if (abandon_revs.len > 0) {
      const char **ab_argv = xmalloc((abandon_revs.len + 5) * sizeof(char *));
      idx = 0;
      ab_argv[idx++] = "jj";
      ab_argv[idx++] = "-R";
      ab_argv[idx++] = jj_repo;
      ab_argv[idx++] = "abandon";
      for (size_t i = 0; i < abandon_revs.len; i++) ab_argv[idx++] = abandon_revs.items[i];
      ab_argv[idx++] = NULL;
      must_run_to_stderr(ab_argv, NULL);
      free(ab_argv);
    }

    for (size_t i = 0; i < jj_paths.len; i++) sl_push(&rm_paths, jj_paths.items[i]);
  }

  for (size_t i = 0; i < git_paths.len; i++) {
    remove_git_worktree_and_branch(git_repos.items[i], git_paths.items[i], git_branches.items[i]);
  }

  if (rm_paths.len > 0) rm_many_parallel(rm_paths.items, rm_paths.len);

  free(jj_repo);
  sl_free(&jj_names);
  sl_free(&jj_paths);
  sl_free(&jj_revs);
  sl_free(&abandon_revs);
  sl_free(&git_paths);
  sl_free(&git_repos);
  sl_free(&git_branches);
  sl_free(&rm_paths);
}

static void jj_escape_template(Buf *b, const char *s) {
  for (const char *p = s; *p; p++) {
    if (*p == '\\' || *p == '"') buf_putc(b, '\\');
    buf_putc(b, *p);
  }
}

static size_t *count_workspace_revs(const char *repo, const StrList *revs) {
  size_t *counts = xmalloc((revs->len ? revs->len : 1) * sizeof(size_t));
  for (size_t i = 0; i < revs->len; i++) counts[i] = 0;
  if (revs->len == 0) return counts;
  if (revs->len == 1) {
    const char *argv[] = {
      "jj", "-R", repo, "--ignore-working-copy", "log", "--no-graph", "-r", revs->items[0], "-T", "\"x\\n\"", NULL
    };
    char *out = must_run_capture(argv, NULL, NULL, false);
    counts[0] = count_newlines(out);
    free(out);
    return counts;
  }

  Buf all_revs, tmpl;
  buf_init(&all_revs);
  buf_init(&tmpl);
  for (size_t i = 0; i < revs->len; i++) {
    if (i > 0) {
      buf_put(&all_revs, " | ");
      buf_put(&tmpl, " ++ ");
    }
    buf_printf(&all_revs, "(%s)", revs->items[i]);
    buf_put(&tmpl, "if(self.contained_in(\"");
    jj_escape_template(&tmpl, revs->items[i]);
    buf_printf(&tmpl, "\"), \"%zu\\n\", \"\")", i);
  }

  const char *argv[] = {
    "jj", "-R", repo, "--ignore-working-copy", "log", "--no-graph", "-r", all_revs.data, "-T", tmpl.data, NULL
  };
  char *out = must_run_capture(argv, NULL, NULL, false);
  const char *p = out;
  while (*p) {
    const char *nl = strchr(p, '\n');
    size_t llen = nl ? (size_t)(nl - p) : strlen(p);
    if (llen > 0) {
      char *tok = xstrdup_n(p, llen);
      char *end = NULL;
      unsigned long idx = strtoul(tok, &end, 10);
      if (end && *end == '\0' && idx < revs->len) counts[idx]++;
      free(tok);
    }
    if (!nl) break;
    p = nl + 1;
  }
  free(out);
  buf_free(&all_revs);
  buf_free(&tmpl);
  return counts;
}

static char *jj_workspace_root_named(const char *repo, const char *name) {
  const char *argv[] = { "jj", "-R", repo, "--ignore-working-copy", "workspace", "root", "--name", name, NULL };
  char *out = NULL;
  size_t len = 0;
  if (run_capture(argv, NULL, &out, &len, true) == 0) {
    trim_trailing_nl(out, &len);
    return out;
  }
  free(out);
  return NULL;
}

static char *git_status_porcelain(const char *path) {
  const char *argv[] = { "git", "-C", path, "status", "--porcelain", NULL };
  return must_run_capture(argv, NULL, NULL, false);
}

static char *find_git_worktree_for_branch(const char *repo, const char *branch) {
  const char *argv[] = { "git", "-C", repo, "worktree", "list", "--porcelain", NULL };
  char *out = must_run_capture(argv, NULL, NULL, false);
  Buf needle;
  buf_init(&needle);
  buf_printf(&needle, "branch refs/heads/%s", branch);

  char *cur_wt = NULL;
  char *found = NULL;
  const char *p = out;
  while (*p) {
    const char *nl = strchr(p, '\n');
    size_t llen = nl ? (size_t)(nl - p) : strlen(p);
    char *line = xstrdup_n(p, llen);
    if (strncmp(line, "worktree ", 9) == 0) {
      free(cur_wt);
      cur_wt = xstrdup(line + 9);
    } else if (strcmp(line, needle.data) == 0 && cur_wt) {
      free(found);
      found = xstrdup(cur_wt);
    }
    free(line);
    if (!nl) break;
    p = nl + 1;
  }
  free(cur_wt);
  buf_free(&needle);
  free(out);
  return found;
}

static void cmd_land(int argc, char **argv) {
  if (argc <= 0) usage();
  const char *root_argv[] = { "jj", "root", NULL };
  char *repo = NULL;
  size_t rlen = 0;
  if (run_capture(root_argv, NULL, &repo, &rlen, true) != 0) {
    free(repo);
    die("land runs inside a JJ repository; in a Git-only repository use 'wt merge'");
  }
  trim_trailing_nl(repo, &rlen);
  if (rlen == 0) {
    free(repo);
    die("land runs inside a JJ repository; in a Git-only repository use 'wt merge'");
  }

  StrList ws_all_names, ws_all_paths, ws_all_norms;
  sl_init(&ws_all_names);
  sl_init(&ws_all_paths);
  sl_init(&ws_all_norms);

  const char *wl_argv[] = {
    "jj", "-R", repo, "workspace", "list", "-T", "name ++ \"\\t\" ++ if(self.root(), self.root(), \"\") ++ \"\\n\"", NULL
  };
  char *wl_out = NULL;
  size_t wl_len = 0;
  if (run_capture(wl_argv, NULL, &wl_out, &wl_len, true) == 0 && wl_len > 0) {
    const char *p = wl_out;
    while (*p) {
      const char *nl = strchr(p, '\n');
      size_t llen = nl ? (size_t)(nl - p) : strlen(p);
      const char *tab = memchr(p, '\t', llen);
      if (tab) {
        size_t nlen = (size_t)(tab - p);
        if (nlen > 0) {
          char *wn = xstrdup_n(p, nlen);
          char *wr = xstrdup_n(tab + 1, llen - nlen - 1);
          sl_push_own(&ws_all_names, wn);
          sl_push(&ws_all_paths, wr);
          if (wr[0] != '\0' && is_dir(wr)) {
            char *norm = resolve_realpath(wr);
            sl_push_own(&ws_all_norms, norm ? norm : xstrdup(wr));
          } else {
            sl_push(&ws_all_norms, wr);
          }
          free(wr);
        }
      }
      if (!nl) break;
      p = nl + 1;
    }
  }
  free(wl_out);

  StrList jj_names, jj_paths, jj_labels;
  StrList git_targets, git_paths;
  sl_init(&jj_names);
  sl_init(&jj_paths);
  sl_init(&jj_labels);
  sl_init(&git_targets);
  sl_init(&git_paths);

  for (int i = 0; i < argc; i++) {
    char *target = xstrdup(argv[i]);
    char *path = NULL;
    char *name = NULL;
    if (is_dir(target)) {
      path = resolve_realpath(target);
      if (!path) exit(1);
      for (size_t k = 0; k < ws_all_names.len; k++) {
        if (ws_all_norms.items[k][0] != '\0' && strcmp(ws_all_norms.items[k], path) == 0) {
          name = xstrdup(ws_all_names.items[k]);
          free(target);
          target = xstrdup(name);
          break;
        }
      }
      if (!name) {
        name = workspace_name_at(path);
        if (name) {
          free(target);
          target = xstrdup(name);
        }
      }
    } else {
      for (size_t k = 0; k < ws_all_names.len; k++) {
        if (strcmp(ws_all_names.items[k], target) == 0) {
          name = xstrdup(target);
          if (ws_all_paths.items[k][0] != '\0') {
            path = xstrdup(ws_all_paths.items[k]);
          } else {
            path = jj_workspace_root_named(repo, target);
            if (!path) path = xstrdup("");
          }
          break;
        }
      }
    }

    char *fallback_path = NULL;
    if (name || (fallback_path = jj_workspace_root_named(repo, target)) != NULL) {
      if (!name) {
        path = fallback_path;
      } else {
        free(fallback_path);
      }
      if (!path) path = xstrdup("");
      free(name);
      name = xstrdup(target);
      if (sl_contains(&jj_names, name)) {
        free(name);
        free(path);
        free(target);
        continue;
      }
      if (strcmp(path, repo) == 0) {
        die("cannot land current workspace '%s' into itself", name);
      }
      const char *st_argv[] = { "jj", "-R", path, "status", NULL };
      must_run_quiet_stdout(st_argv, NULL, false);
      sl_push_own(&jj_names, name);
      sl_push_own(&jj_paths, path);
      sl_push_own(&jj_labels, target);
    } else {
      if (is_dir(target)) {
        if (!path) {
          path = resolve_realpath(target);
          if (!path) exit(1);
        }
        char *porc = git_status_porcelain(path);
        if (porc[0] != '\0') die("%s has uncommitted changes; commit them there first", path);
        free(porc);
        char *branch = git_current_branch(path);
        if (branch[0] == '\0') {
          free(branch);
          char *base = path_basename(path);
          Buf br;
          buf_init(&br);
          buf_printf(&br, "land/%s", base);
          free(base);
          branch = buf_take(&br);
          const char *bf_argv[] = { "git", "-C", path, "branch", "-f", branch, "HEAD", NULL };
          must_run_quiet_stdout(bf_argv, NULL, false);
        }
        free(target);
        target = branch;
      }
      if (sl_contains(&git_targets, target)) {
        free(target);
        free(path);
        continue;
      }
      sl_push_own(&git_targets, target);
      sl_push(&git_paths, path ? path : "");
      free(path);
    }
  }

  sl_free(&ws_all_names);
  sl_free(&ws_all_paths);
  sl_free(&ws_all_norms);

  if (git_targets.len > 0) {
    const char *imp_argv[] = { "jj", "-R", repo, "git", "import", NULL };
    must_run_to_stderr(imp_argv, NULL);
    for (size_t i = 0; i < git_targets.len; i++) {
      const char *target = git_targets.items[i];
      Buf bm_rev;
      buf_init(&bm_rev);
      buf_printf(&bm_rev, "bookmarks(exact:\"%s\")", target);
      const char *bm_argv[] = {
        "jj", "-R", repo, "--ignore-working-copy", "log", "--no-graph", "-r", bm_rev.data, "-T", "\"x\"", NULL
      };
      char *bm_out = must_run_capture(bm_argv, NULL, NULL, false);
      bool found = strchr(bm_out, 'x') != NULL;
      free(bm_out);
      buf_free(&bm_rev);
      if (!found) die("no JJ workspace, Git branch, or checkout named '%s'", target);

      if (git_paths.items[i][0] == '\0') {
        char *p = find_git_worktree_for_branch(repo, target);
        if (p) {
          char *porc = git_status_porcelain(p);
          if (porc[0] != '\0') die("%s has uncommitted changes; commit them there first", p);
          free(porc);
          free(git_paths.items[i]);
          git_paths.items[i] = p;
        }
      }
    }
  }

  size_t *jj_counts = NULL;
  RmPool rm_pool;
  memset(&rm_pool, 0, sizeof(rm_pool));

  if (jj_names.len > 0) {
    StrList base_lines, jj_revs, abandon_revs, land_labels;
    list_base_names(repo, true, &base_lines);
    sl_init(&jj_revs);
    sl_init(&abandon_revs);
    sl_init(&land_labels);

    for (size_t i = 0; i < jj_names.len; i++) {
      const char *name = jj_names.items[i];
      bool has_base = has_base_in_list(&base_lines, name);
      if (has_base) sl_push_own(&abandon_revs, abandon_revset_for(name));
      sl_push_own(&jj_revs, workspace_work(name, "@", has_base));
    }
    sl_free(&base_lines);

    jj_counts = count_workspace_revs(repo, &jj_revs);
    size_t land_n = 0;
    Buf land_revset;
    buf_init(&land_revset);
    for (size_t i = 0; i < jj_names.len; i++) {
      if (jj_counts[i] > 0) {
        land_n++;
        sl_push(&land_labels, jj_labels.items[i]);
        if (land_revset.len > 0) buf_put(&land_revset, " | ");
        buf_printf(&land_revset, "(%s)", jj_revs.items[i]);
      }
    }

    if (land_n > 0) {
      const char *rb_argv[] = { "jj", "-R", repo, "rebase", "-r", land_revset.data, "--insert-before", "@", NULL };
      must_run_to_stderr(rb_argv, NULL);
      if (land_n > 1) {
        const char *pl_argv[] = {
          "jj", "-R", repo, "--ignore-working-copy", "log", "--no-graph", "-r", "@", "-T", "parents.len()", NULL
        };
        char *pl_out = must_run_capture(pl_argv, NULL, NULL, false);
        long plen = strtol(pl_out, NULL, 10);
        free(pl_out);
        if (plen > 1) {
          Buf msg;
          buf_init(&msg);
          buf_put(&msg, "land:");
          for (size_t i = 0; i < land_labels.len; i++) buf_printf(&msg, " %s", land_labels.items[i]);
          const char *new_argv[] = {
            "jj", "-R", repo, "new", "--no-edit", "--insert-before", "@", "-m", msg.data, NULL
          };
          must_run_to_stderr(new_argv, NULL);
          buf_free(&msg);
        }
      }
    }
    buf_free(&land_revset);
    sl_free(&land_labels);
    sl_free(&jj_revs);

    const char **fg_argv = xmalloc((jj_names.len + 6) * sizeof(char *));
    size_t idx = 0;
    fg_argv[idx++] = "jj";
    fg_argv[idx++] = "-R";
    fg_argv[idx++] = repo;
    fg_argv[idx++] = "workspace";
    fg_argv[idx++] = "forget";
    for (size_t i = 0; i < jj_names.len; i++) fg_argv[idx++] = jj_names.items[i];
    fg_argv[idx++] = NULL;
    must_run_to_stderr(fg_argv, NULL);
    free(fg_argv);

    rm_async_start(&rm_pool, jj_paths.items, jj_paths.len);

    if (abandon_revs.len > 0) {
      const char **ab_argv = xmalloc((abandon_revs.len + 5) * sizeof(char *));
      idx = 0;
      ab_argv[idx++] = "jj";
      ab_argv[idx++] = "-R";
      ab_argv[idx++] = repo;
      ab_argv[idx++] = "abandon";
      for (size_t i = 0; i < abandon_revs.len; i++) ab_argv[idx++] = abandon_revs.items[i];
      ab_argv[idx++] = NULL;
      must_run_to_stderr(ab_argv, NULL);
      free(ab_argv);
    }
    sl_free(&abandon_revs);
  }

  size_t *git_counts = xmalloc((git_targets.len ? git_targets.len : 1) * sizeof(size_t));
  for (size_t i = 0; i < git_targets.len; i++) {
    const char *target = git_targets.items[i];
    Buf revs;
    buf_init(&revs);
    buf_printf(&revs, "(::bookmarks(exact:\"%s\") ~ ::@) ~ empty()", target);
    const char *cnt_argv[] = {
      "jj", "-R", repo, "--ignore-working-copy", "log", "--no-graph", "-r", revs.data, "-T", "\"x\\n\"", NULL
    };
    char *cnt_out = must_run_capture(cnt_argv, NULL, NULL, false);
    size_t count = count_newlines(cnt_out);
    free(cnt_out);
    git_counts[i] = count;
    if (count > 0) {
      const char *rb_argv[] = { "jj", "-R", repo, "rebase", "-r", revs.data, "--insert-before", "@", NULL };
      must_run_to_stderr(rb_argv, NULL);
    }
    buf_free(&revs);
    const char *p = git_paths.items[i];
    if (p[0] != '\0' && strcmp(p, repo) != 0) {
      const char *wt_argv[] = { "git", "-C", repo, "worktree", "remove", "--force", p, NULL };
      must_run_to_stderr(wt_argv, NULL);
    }
  }

  const char *cf_argv[] = {
    "jj", "-R", repo, "--ignore-working-copy", "log", "--no-graph", "-r", "conflicts() & ::@", "-T", "\"x\"", NULL
  };
  char *cf_out = must_run_capture(cf_argv, NULL, NULL, false);
  bool has_conflicts = strchr(cf_out, 'x') != NULL;
  free(cf_out);

  rm_async_wait(&rm_pool);

  for (size_t i = 0; i < jj_names.len; i++) {
    printf("agent-checkout: landed %zu commits from %s under @\n", jj_counts[i], jj_labels.items[i]);
  }
  for (size_t i = 0; i < git_targets.len; i++) {
    printf("agent-checkout: landed %zu commits from %s under @\n", git_counts[i], git_targets.items[i]);
  }
  if (has_conflicts) {
    printf("agent-checkout: conflicts below @; inspect with: jj log -r \"conflicts() & ::@\"\n");
  }

  free(jj_counts);
  free(git_counts);
  free(repo);
  sl_free(&jj_names);
  sl_free(&jj_paths);
  sl_free(&jj_labels);
  sl_free(&git_targets);
  sl_free(&git_paths);
}

typedef struct {
  char *name;
  char *path;
  bool exists;
  size_t commits;
  size_t changed_files;
  bool is_empty;
} WsStatus;

static void cmd_status(int argc, char **argv) {
  char *cwd = get_cwd_alloc();
  if (!cwd) die("cannot determine current working directory");
  bool json = false;

  int i = 0;
  while (i < argc) {
    const char *arg = argv[i];
    if (strcmp(arg, "--json") == 0) {
      json = true;
      i++;
    } else if (strcmp(arg, "--cwd") == 0) {
      if (i + 1 >= argc) usage();
      free(cwd);
      cwd = xstrdup(argv[i + 1]);
      i += 2;
    } else if (strncmp(arg, "--cwd=", 6) == 0) {
      free(cwd);
      cwd = xstrdup(arg + 6);
      i++;
    } else {
      usage();
    }
  }

  if (!is_dir(cwd)) die("cwd '%s' is not a directory", cwd);

  WsStatus *rows = NULL;
  size_t count = 0;
  size_t cap = 0;

  char *root = detect_jj_root(cwd);
  if (root) {
    const char *wl_argv[] = {
      "jj", "-R", root, "workspace", "list", "-T",
      "name ++ \"\\t\" ++ if(self.root(), self.root(), \"\") ++ \"\\t\" ++ target.empty() ++ \"\\t\" ++ target.diff().files().len() ++ \"\\n\"",
      NULL
    };
    char *wl_out = NULL;
    size_t wl_len = 0;
    if (run_capture(wl_argv, NULL, &wl_out, &wl_len, true) == 0 && wl_len > 0) {
      const char *p = wl_out;
      while (*p) {
        const char *nl = strchr(p, '\n');
        size_t llen = nl ? (size_t)(nl - p) : strlen(p);
        const char *t1 = memchr(p, '\t', llen);
        const char *t2 = t1 ? memchr(t1 + 1, '\t', (size_t)(p + llen - (t1 + 1))) : NULL;
        const char *t3 = t2 ? memchr(t2 + 1, '\t', (size_t)(p + llen - (t2 + 1))) : NULL;
        if (t1 && t2 && t3) {
          size_t nlen = (size_t)(t1 - p);
          char *ws_name = xstrdup_n(p, nlen);
          if (ws_name[0] != '\0' && strcmp(ws_name, "default") != 0) {
            char *ws_root = xstrdup_n(t1 + 1, (size_t)(t2 - (t1 + 1)));
            char *ws_empty_s = xstrdup_n(t2 + 1, (size_t)(t3 - (t2 + 1)));
            char *ws_files_s = xstrdup_n(t3 + 1, (size_t)(p + llen - (t3 + 1)));
            if (ws_root[0] == '\0') {
              free(ws_root);
              ws_root = jj_workspace_root_named(root, ws_name);
              if (!ws_root) ws_root = xstrdup("");
            }
            if (count == cap) {
              cap = cap ? cap * 2 : 8;
              rows = xrealloc(rows, cap * sizeof(WsStatus));
            }
            rows[count].name = ws_name;
            rows[count].path = ws_root;
            rows[count].exists = (ws_root[0] != '\0' && is_dir(ws_root));
            rows[count].commits = 0;
            rows[count].changed_files = ws_files_s[0] ? (size_t)strtoul(ws_files_s, NULL, 10) : 0;
            rows[count].is_empty = (strcmp(ws_empty_s, "true") == 0);
            count++;
            free(ws_empty_s);
            free(ws_files_s);
          } else {
            free(ws_name);
          }
        }
        if (!nl) break;
        p = nl + 1;
      }
    }
    free(wl_out);

    if (count > 0) {
      StrList base_lines, ws_revs;
      list_base_names(root, true, &base_lines);
      sl_init(&ws_revs);
      for (size_t k = 0; k < count; k++) {
        bool has_base = has_base_in_list(&base_lines, rows[k].name);
        sl_push_own(&ws_revs, workspace_work(rows[k].name, "@", has_base));
      }
      sl_free(&base_lines);
      size_t *counts = count_workspace_revs(root, &ws_revs);
      for (size_t k = 0; k < count; k++) rows[k].commits = counts[k];
      free(counts);
      sl_free(&ws_revs);
    }
    free(root);
  } else {
    root = detect_git_root(cwd);
    if (!root) die("'%s' is not inside a JJ or Git repository", cwd);
    char *main_root = git_common_repo(cwd);
    if (is_dir(main_root)) {
      char *norm = resolve_realpath(main_root);
      if (norm) {
        free(main_root);
        main_root = norm;
      }
    }
    const char *wl_argv[] = { "git", "-C", root, "worktree", "list", "--porcelain", NULL };
    char *wl_out = must_run_capture(wl_argv, NULL, NULL, false);

    char *wt_path = NULL;
    char *wt_head = NULL;
    char *wt_branch = NULL;
    bool is_main = false;

    const char *p = wl_out;
    for (;;) {
      const char *nl = strchr(p, '\n');
      size_t llen = nl ? (size_t)(nl - p) : strlen(p);
      char *line = xstrdup_n(p, llen);

      if (strncmp(line, "worktree ", 9) == 0) {
        free(wt_path);
        free(wt_head);
        free(wt_branch);
        wt_path = xstrdup(line + 9);
        wt_head = xstrdup("");
        wt_branch = xstrdup("");
        is_main = (strcmp(wt_path, main_root) == 0);
      } else if (strncmp(line, "HEAD ", 5) == 0) {
        free(wt_head);
        wt_head = xstrdup(line + 5);
      } else if (strncmp(line, "branch ", 7) == 0) {
        free(wt_branch);
        if (strncmp(line, "branch refs/heads/", 18) == 0) {
          wt_branch = xstrdup(line + 18);
        } else {
          wt_branch = xstrdup(line);
        }
      } else if (line[0] == '\0') {
        if (wt_path && wt_path[0] != '\0' && !is_main) {
          char *ws_name = (wt_branch && wt_branch[0] != '\0') ? xstrdup(wt_branch) : path_basename(wt_path);
          bool exists = is_dir(wt_path);
          size_t wt_files = 0;
          if (exists) {
            const char *st_argv[] = { "git", "-C", wt_path, "status", "--porcelain", NULL };
            char *st_out = NULL;
            if (run_capture(st_argv, NULL, &st_out, NULL, true) == 0) {
              wt_files = count_newlines(st_out);
            }
            free(st_out);
          }
          size_t wt_count = 0;
          if (wt_head && wt_head[0] != '\0') {
            Buf range;
            buf_init(&range);
            buf_printf(&range, "HEAD..%s", wt_head);
            const char *rl_argv[] = { "git", "-C", main_root, "rev-list", "--count", range.data, NULL };
            char *rl_out = NULL;
            if (run_capture(rl_argv, NULL, &rl_out, NULL, true) == 0) {
              wt_count = (size_t)strtoul(rl_out, NULL, 10);
            }
            free(rl_out);
            buf_free(&range);
          }
          if (count == cap) {
            cap = cap ? cap * 2 : 8;
            rows = xrealloc(rows, cap * sizeof(WsStatus));
          }
          rows[count].name = ws_name;
          rows[count].path = xstrdup(wt_path);
          rows[count].exists = exists;
          rows[count].commits = wt_count;
          rows[count].changed_files = wt_files;
          rows[count].is_empty = (wt_files == 0);
          count++;
        }
        free(wt_path);
        wt_path = NULL;
      }
      free(line);
      if (!nl) {
        if (wt_path && wt_path[0] != '\0') {
          p += llen;
          continue;
        }
        break;
      }
      p = nl + 1;
    }
    free(wt_path);
    free(wt_head);
    free(wt_branch);
    free(wl_out);
    free(main_root);
    free(root);
  }

  if (json) {
    if (count == 0) {
      printf("[]\n");
    } else {
      Buf jb;
      buf_init(&jb);
      buf_putc(&jb, '[');
      for (size_t k = 0; k < count; k++) {
        bool dirty = (rows[k].changed_files > 0) || !rows[k].is_empty;
        bool clean = !dirty;
        if (k > 0) buf_putc(&jb, ',');
        buf_put(&jb, "{\"name\":");
        jwrite_str(&jb, rows[k].name);
        buf_put(&jb, ",\"path\":");
        jwrite_str(&jb, rows[k].path);
        buf_printf(&jb, ",\"exists\":%s,\"commits\":%zu,\"changed_files\":%zu,\"dirty\":%s,\"clean\":%s}",
                   rows[k].exists ? "true" : "false",
                   rows[k].commits,
                   rows[k].changed_files,
                   dirty ? "true" : "false",
                   clean ? "true" : "false");
      }
      buf_put(&jb, "]\n");
      fwrite(jb.data, 1, jb.len, stdout);
      buf_free(&jb);
    }
  } else {
    for (size_t k = 0; k < count; k++) {
      bool dirty = (rows[k].changed_files > 0) || !rows[k].is_empty;
      printf("%s\t%s\t%s\t%zu\t%zu\t%s\n",
             rows[k].name,
             rows[k].path,
             rows[k].exists ? "true" : "false",
             rows[k].commits,
             rows[k].changed_files,
             dirty ? "dirty" : "clean");
    }
  }

  for (size_t k = 0; k < count; k++) {
    free(rows[k].name);
    free(rows[k].path);
  }
  free(rows);
  free(cwd);
}

int main(int argc, char **argv) {
  init_path();
  if (argc < 2) usage();
  const char *cmd = argv[1];
  if (strcmp(cmd, "create") == 0) {
    cmd_create();
  } else if (strcmp(cmd, "create-many") == 0) {
    cmd_create_many(argc - 2, argv + 2);
  } else if (strcmp(cmd, "remove") == 0) {
    cmd_remove();
  } else if (strcmp(cmd, "remove-many") == 0) {
    cmd_remove_many(argc - 2, argv + 2);
  } else if (strcmp(cmd, "land") == 0) {
    cmd_land(argc - 2, argv + 2);
  } else if (strcmp(cmd, "status") == 0) {
    cmd_status(argc - 2, argv + 2);
  } else {
    usage();
  }
  return 0;
}
