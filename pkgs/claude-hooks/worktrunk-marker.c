#include "hooklib.h"

static bool head_is_branch(const char *head_path) {
  size_t len = 0;
  char *head = read_file_all(head_path, &len);
  if (!head) return false;
  bool ok = len >= 16 && strncmp(head, "ref: refs/heads/", 16) == 0;
  free(head);
  return ok;
}

static bool parse_gitdir_head(const char *dotgit_path, const char *repo_dir, Buf *head_path) {
  size_t len = 0;
  char *content = read_file_all(dotgit_path, &len);
  if (!content) return false;
  if (len < 7 || strncmp(content, "gitdir:", 7) != 0) {
    free(content);
    return false;
  }
  char *p = content + 7;
  while (*p == ' ' || *p == '\t') p++;
  char *eol = strpbrk(p, "\r\n");
  if (eol) *eol = '\0';
  size_t plen = strlen(p);
  while (plen > 0 && (p[plen - 1] == ' ' || p[plen - 1] == '\t')) {
    p[--plen] = '\0';
  }
  if (plen == 0) {
    free(content);
    return false;
  }
  while (plen > 1 && p[plen - 1] == '/') {
    p[--plen] = '\0';
  }
  if (p[0] == '/') {
    if (strcmp(p, "/") == 0) {
      buf_put(head_path, "/HEAD");
    } else {
      buf_printf(head_path, "%s/HEAD", p);
    }
  } else if (strcmp(repo_dir, "/") == 0) {
    buf_printf(head_path, "/%s/HEAD", p);
  } else {
    buf_printf(head_path, "%s/%s/HEAD", repo_dir, p);
  }
  free(content);
  return true;
}

static bool on_git_branch(const char *cwd) {
  if (!cwd || cwd[0] != '/') return false;
  char *dir = xstrdup(cwd);
  size_t len = strlen(dir);
  while (len > 1 && dir[len - 1] == '/') {
    dir[--len] = '\0';
  }
  bool result = false;
  Buf dotgit;
  Buf head_path;
  buf_init(&dotgit);
  buf_init(&head_path);
  for (;;) {
    dotgit.len = 0;
    if (strcmp(dir, "/") == 0) {
      buf_put(&dotgit, "/.git");
    } else {
      buf_printf(&dotgit, "%s/.git", dir);
    }
    struct stat st;
    if (lstat(dotgit.data, &st) == 0) {
      if (S_ISDIR(st.st_mode)) {
        head_path.len = 0;
        buf_printf(&head_path, "%s/HEAD", dotgit.data);
        result = head_is_branch(head_path.data);
      } else if (S_ISREG(st.st_mode)) {
        head_path.len = 0;
        if (parse_gitdir_head(dotgit.data, dir, &head_path)) {
          result = head_is_branch(head_path.data);
        }
      }
      break;
    }
    if (strcmp(dir, "/") == 0) break;
    char *slash = strrchr(dir, '/');
    if (!slash) break;
    if (slash == dir) {
      dir[1] = '\0';
    } else {
      *slash = '\0';
    }
  }
  buf_free(&dotgit);
  buf_free(&head_path);
  free(dir);
  return result;
}

int main(int argc, char **argv) {
  if (argc < 2) return 0;
  const char *subcmd = NULL;
  const char *glyph = NULL;
  if (strcmp(argv[1], "working") == 0) {
    subcmd = "set";
    glyph = "\xF0\x9F\xA4\x96";
  } else if (strcmp(argv[1], "waiting") == 0) {
    subcmd = "set";
    glyph = "\xF0\x9F\x92\xAC";
  } else if (strcmp(argv[1], "clear") == 0) {
    subcmd = "clear";
  } else {
    return 0;
  }

  char cwd[PATH_MAX];
  if (!getcwd(cwd, sizeof(cwd))) return 0;
  if (!on_git_branch(cwd)) return 0;

  const char *wt_bin = getenv("WT_BIN_OVERRIDE");
  if (!wt_bin || !wt_bin[0]) {
#ifdef WT_BIN
    wt_bin = WT_BIN;
#else
    wt_bin = "wt";
#endif
  }

  pid_t pid = fork();
  if (pid < 0) return 0;
  if (pid == 0) {
    int devnull = open("/dev/null", O_RDWR);
    if (devnull < 0) _exit(127);
    dup2(devnull, STDIN_FILENO);
    dup2(devnull, STDOUT_FILENO);
    dup2(devnull, STDERR_FILENO);
    if (devnull > 2) close(devnull);
    const char *wt_argv[] = {
      wt_bin, "config", "state", "marker", subcmd, glyph, NULL
    };
    execvp(wt_bin, (char *const *)wt_argv);
    _exit(127);
  }

  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  return 0;
}
