#define _DARWIN_C_SOURCE
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const char usage[] =
  "usage: home-files-builder OUT OVERLAP LNDIR MANIFEST\n"
  "  OVERLAP   home.fileOverlapResolution: ignore | error | override\n"
  "  MANIFEST  five lines per home.file entry: source, target, executable,\n"
  "            recursive, ignorelinks. executable is \"inherit\", \"1\" or \"\";\n"
  "            recursive and ignorelinks are \"1\" or \"\".";

static void die(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc('\n', stderr);
  exit(1);
}

static char *xstrdup(const char *s) {
  char *copy = strdup(s);
  if (!copy) die("out of memory");
  return copy;
}

static int is_dir(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0;
}

static void realpath_canonicalize_missing(const char *path, char *out, int depth) {
  if (depth > 40) die("too many levels of symbolic links: %s", path);
  if (path[0] != '/') die("expected an absolute path: %s", path);

  char work[PATH_MAX];
  if (strlen(path) >= sizeof work) die("path too long: %s", path);
  strcpy(work, path);

  size_t len = 0;
  out[0] = '\0';
  char *save = NULL;
  for (char *part = strtok_r(work, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
    if (strcmp(part, ".") == 0) continue;
    if (strcmp(part, "..") == 0) {
      while (len > 0 && out[--len] != '/') { }
      out[len] = '\0';
      continue;
    }
    size_t part_len = strlen(part);
    if (len + 1 + part_len >= PATH_MAX) die("path too long: %s", path);
    size_t before = len;
    out[len++] = '/';
    memcpy(out + len, part, part_len + 1);
    len += part_len;

    struct stat st;
    if (lstat(out, &st) != 0 || !S_ISLNK(st.st_mode)) continue;

    char link[PATH_MAX];
    ssize_t n = readlink(out, link, sizeof link - 1);
    if (n < 0) die("readlink %s: %s", out, strerror(errno));
    link[n] = '\0';

    char joined[PATH_MAX * 2];
    if (link[0] == '/') {
      snprintf(joined, sizeof joined, "%s", link);
    } else {
      out[before] = '\0';
      snprintf(joined, sizeof joined, "%s/%s", out, link);
    }
    char resolved[PATH_MAX];
    realpath_canonicalize_missing(joined, resolved, depth + 1);
    strcpy(out, resolved);
    len = strlen(out);
    if (len == 1) {
      len = 0;
      out[0] = '\0';
    }
  }
  if (len == 0) strcpy(out, "/");
}

static void mkdir_p(const char *path) {
  if (is_dir(path)) return;
  char work[PATH_MAX];
  if (strlen(path) >= sizeof work) die("path too long: %s", path);
  strcpy(work, path);
  for (char *p = work + 1; ; p++) {
    if (*p != '/' && *p != '\0') continue;
    char saved = *p;
    *p = '\0';
    if (mkdir(work, 0777) != 0 && errno != EEXIST) die("mkdir %s: %s", work, strerror(errno));
    if (saved == '\0') break;
    *p = saved;
  }
  if (!is_dir(path)) die("mkdir %s: not a directory", path);
}

static const char *inside_existing_dir(const char *source, const char *target, char *buf, size_t size) {
  if (!is_dir(target)) return target;
  const char *base = strrchr(source, '/');
  int len = snprintf(buf, size, "%s/%s", target, base ? base + 1 : source);
  if (len < 0 || (size_t)len >= size) die("path too long: %s/%s", target, base ? base + 1 : source);
  return buf;
}

static void ln_s(const char *source, const char *target) {
  char buf[PATH_MAX];
  target = inside_existing_dir(source, target, buf, sizeof buf);
  if (symlink(source, target) != 0) die("ln -s %s %s: %s", source, target, strerror(errno));
}

static void copy_with_owner_execute_bit(const char *source, const char *target, int executable) {
  int in = open(source, O_RDONLY);
  if (in < 0) die("cp %s: %s", source, strerror(errno));
  int out = open(target, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (out < 0) die("cp %s: %s", target, strerror(errno));
  char buf[1 << 16];
  ssize_t n;
  while ((n = read(in, buf, sizeof buf)) > 0) {
    for (ssize_t off = 0; off < n; ) {
      ssize_t w = write(out, buf + off, (size_t)(n - off));
      if (w < 0) die("write %s: %s", target, strerror(errno));
      off += w;
    }
  }
  if (n < 0) die("read %s: %s", source, strerror(errno));
  if (fchmod(out, executable ? 0755 : 0644) != 0) die("chmod %s: %s", target, strerror(errno));
  close(in);
  if (close(out) != 0) die("close %s: %s", target, strerror(errno));
}

enum { EXECUTABLE_INHERIT = -1 };

static int wanted_executable(const char *executable) {
  if (strcmp(executable, "inherit") == 0) return EXECUTABLE_INHERIT;
  return executable[0] != '\0';
}

static void insert_file_entry(const char *source, const char *target, const char *executable) {
  int wanted = wanted_executable(executable);
  int is_executable = access(source, X_OK) == 0;
  if (wanted == EXECUTABLE_INHERIT || wanted == is_executable) {
    ln_s(source, target);
    return;
  }
  char buf[PATH_MAX];
  copy_with_owner_execute_bit(source, inside_existing_dir(source, target, buf, sizeof buf), wanted);
}

static int linked_wanted;

static int set_linked_file_executable_bit(const char *path, const struct stat *st, int type, struct FTW *ftw) {
  (void)ftw;
  (void)type;
  if (!S_ISREG(st->st_mode) && !S_ISLNK(st->st_mode)) return 0;
  if (is_dir(path) || !exists(path)) return 0;
  if ((access(path, X_OK) == 0) == linked_wanted) return 0;

  char tmp[PATH_MAX];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
  int fd = mkstemp(tmp);
  if (fd < 0) die("mktemp %s: %s", tmp, strerror(errno));
  close(fd);
  copy_with_owner_execute_bit(path, tmp, linked_wanted);
  if (rename(tmp, path) != 0) die("mv %s %s: %s", tmp, path, strerror(errno));
  return 0;
}

static void run_lndir(const char *lndir, int ignorelinks, const char *source, const char *target) {
  pid_t pid = fork();
  if (pid < 0) die("fork: %s", strerror(errno));
  if (pid == 0) {
    if (ignorelinks) execl(lndir, "lndir", "-silent", "-ignorelinks", source, target, (char *)NULL);
    else execl(lndir, "lndir", "-silent", source, target, (char *)NULL);
    fprintf(stderr, "exec %s: %s\n", lndir, strerror(errno));
    _exit(127);
  }
  int status;
  if (waitpid(pid, &status, 0) < 0) die("waitpid: %s", strerror(errno));
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) die("lndir %s %s failed", source, target);
}

static char *next_line(char **cursor) {
  char *line = *cursor;
  if (!line) return NULL;
  char *end = strchr(line, '\n');
  if (end) {
    *end = '\0';
    *cursor = end + 1;
  } else {
    *cursor = NULL;
    if (line[0] == '\0') return NULL;
  }
  return line;
}

static char *read_file(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) die("open %s: %s", path, strerror(errno));
  size_t cap = 1 << 16, len = 0;
  char *buf = malloc(cap);
  if (!buf) die("out of memory");
  size_t n;
  while ((n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
    len += n;
    if (len + 1 >= cap) {
      cap *= 2;
      buf = realloc(buf, cap);
      if (!buf) die("out of memory");
    }
  }
  if (ferror(f)) die("read %s: %s", path, strerror(errno));
  fclose(f);
  buf[len] = '\0';
  return buf;
}

int main(int argc, char **argv) {
  if (argc != 5) die("%s", usage);
  const char *out = argv[1], *overlap = argv[2], *lndir = argv[3];
  if (strcmp(overlap, "ignore") != 0 && strcmp(overlap, "error") != 0 && strcmp(overlap, "override") != 0)
    die("Unknown file resolution overlap \"%s\"", overlap);

  mkdir_p(out);
  char real_out[PATH_MAX];
  realpath_canonicalize_missing(out, real_out, 0);
  size_t real_out_len = strlen(real_out);

  char *manifest = read_file(argv[4]);
  size_t seen_cap = 1024, seen_len = 0;
  char **seen = malloc(seen_cap * sizeof *seen);
  if (!seen) die("out of memory");

  char *cursor = manifest;
  for (;;) {
    char *source = next_line(&cursor);
    if (!source) break;
    char *rel_target = next_line(&cursor);
    char *executable = next_line(&cursor);
    char *recursive = next_line(&cursor);
    char *ignorelinks = next_line(&cursor);
    if (!rel_target || !executable || !recursive || !ignorelinks) die("truncated manifest entry for %s", source);

    int duplicate = 0;
    for (size_t i = 0; i < seen_len && !duplicate; i++) duplicate = strcmp(seen[i], rel_target) == 0;
    if (duplicate) {
      fprintf(stderr, "File conflict for file '%s'\n", rel_target);
      continue;
    }

    char joined[PATH_MAX];
    if (snprintf(joined, sizeof joined, "%s/%s", real_out, rel_target) >= (int)sizeof joined)
      die("path too long: %s", rel_target);

    if (exists(joined) && !is_dir(joined)) {
      fprintf(stderr, "%s conflicts with recursively symlinked file\n", rel_target);
      if (strcmp(overlap, "ignore") == 0) continue;
      if (strcmp(overlap, "error") == 0) return 1;
      if (unlink(joined) != 0) die("rm %s: %s", joined, strerror(errno));
    }

    if (seen_len == seen_cap) {
      seen_cap *= 2;
      seen = realloc(seen, seen_cap * sizeof *seen);
      if (!seen) die("out of memory");
    }
    seen[seen_len++] = xstrdup(rel_target);

    char target[PATH_MAX];
    realpath_canonicalize_missing(joined, target, 0);
    if (strncmp(target, real_out, real_out_len) != 0) {
      fprintf(stderr, "Error installing file '%s' outside $HOME\n", rel_target);
      return 1;
    }

    char parent[PATH_MAX];
    strcpy(parent, target);
    char *slash = strrchr(parent, '/');
    if (slash && slash != parent) *slash = '\0';
    mkdir_p(parent);

    if (!is_dir(source)) {
      insert_file_entry(source, target, executable);
    } else if (recursive[0] == '\0') {
      ln_s(source, target);
    } else {
      mkdir_p(target);
      run_lndir(lndir, ignorelinks[0] != '\0', source, target);
      linked_wanted = wanted_executable(executable);
      if (linked_wanted != EXECUTABLE_INHERIT && nftw(target, set_linked_file_executable_bit, 64, FTW_PHYS) != 0)
        die("walk %s: %s", target, strerror(errno));
    }
  }
  return 0;
}
