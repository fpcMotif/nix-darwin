#include "hooklib.h"
#include <dirent.h>
#include <time.h>

#ifndef ATUIN_BIN
#define ATUIN_BIN "atuin"
#endif

typedef enum {
  PHASE_OTHER,
  PHASE_PRE,
  PHASE_POST,
  PHASE_END
} Phase;

typedef struct {
  Phase phase;
  char *conversation;
  char *command;
  char *cwd;
  char *key;
  char *exit_code;
  char *duration;
} ParsedHook;

static const uint32_t sha256_k[64] = {
  0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
  0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
  0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
  0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
  0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
  0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
  0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
  0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
  0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
  0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
  0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
  0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
  0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
  0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
  0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
  0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static inline uint32_t rotr32(uint32_t x, int n) {
  return (x >> n) | (x << (32 - n));
}

static void sha256_transform(uint32_t state[8], const uint8_t block[64]) {
  uint32_t w[64];
  for (int i = 0; i < 16; i++) {
    w[i] = ((uint32_t)block[i * 4] << 24) |
           ((uint32_t)block[i * 4 + 1] << 16) |
           ((uint32_t)block[i * 4 + 2] << 8) |
           (uint32_t)block[i * 4 + 3];
  }
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
  uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
  for (int i = 0; i < 64; i++) {
    uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
    uint32_t ch = (e & f) ^ ((~e) & g);
    uint32_t temp1 = h + s1 + ch + sha256_k[i] + w[i];
    uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t temp2 = s0 + maj;
    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }
  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
  state[4] += e;
  state[5] += f;
  state[6] += g;
  state[7] += h;
}

static void digest32(const char *s, char out[33]) {
  uint32_t state[8] = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
  };
  const uint8_t *msg = (const uint8_t *)(s ? s : "");
  size_t len = strlen((const char *)msg);
  uint8_t buf[64];
  size_t pos = 0;
  while (len - pos >= 64) {
    sha256_transform(state, msg + pos);
    pos += 64;
  }
  size_t rem = len - pos;
  memset(buf, 0, sizeof(buf));
  if (rem) memcpy(buf, msg + pos, rem);
  buf[rem] = 0x80u;
  if (rem >= 56) {
    sha256_transform(state, buf);
    memset(buf, 0, sizeof(buf));
  }
  uint64_t bit_len = (uint64_t)len * 8u;
  for (int i = 0; i < 8; i++) {
    buf[56 + i] = (uint8_t)(bit_len >> ((7 - i) * 8));
  }
  sha256_transform(state, buf);
  for (int i = 0; i < 4; i++) {
    snprintf(out + i * 8, 9, "%08x", state[i]);
  }
  out[32] = '\0';
}

static const char *str_or_empty(const char *s) {
  return s ? s : "";
}

static char *jval_as_text(const JVal *v) {
  if (!v || v->type == J_NULL) return xstrdup("");
  if (v->type == J_STR) return xstrdup(v->u.s);
  Buf b;
  buf_init(&b);
  jwrite_val(&b, v);
  return buf_take(&b);
}

static char *make_key(const char *conv, const char *suffix) {
  Buf b;
  buf_init(&b);
  buf_printf(&b, "%s:%s", str_or_empty(conv), str_or_empty(suffix));
  return buf_take(&b);
}

static char *re_capture1(const char *text, const char *pattern) {
  if (!text || !text[0]) return NULL;
  regmatch_t pm[2];
  if (!re_match_whole(text, pattern, 0, pm, 2)) return NULL;
  if (pm[1].rm_so < 0 || pm[1].rm_eo < pm[1].rm_so) return NULL;
  return xstrdup_n(text + pm[1].rm_so, (size_t)(pm[1].rm_eo - pm[1].rm_so));
}

static bool parse_hook(const char *harness, const JVal *root, ParsedHook *out) {
  memset(out, 0, sizeof(*out));
  if (!root) {
    out->phase = PHASE_OTHER;
    return strcmp(harness, "agy") == 0 || strcmp(harness, "droid") == 0 ||
           strcmp(harness, "cursor") == 0 || strcmp(harness, "crush") == 0;
  }

  if (strcmp(harness, "agy") == 0) {
    const char *ev = str_or_empty(jobj_str(root, "hookEventName"));
    const char *conv = str_or_empty(jobj_str(root, "conversationId"));
    const JVal *tc = jobj_get(root, "toolCall");
    const JVal *targs = jobj_get(tc, "args");
    const char *cmd = str_or_empty(jobj_str(targs, "CommandLine"));
    const char *cwd = jobj_str(targs, "Cwd");
    if (!cwd || !cwd[0]) cwd = str_or_empty(jobj_str(root, "cwd"));
    out->conversation = xstrdup(conv);
    out->command = xstrdup(cmd);
    out->cwd = xstrdup(cwd);
    out->key = make_key(conv, jobj_str(tc, "id"));
    if (strcmp(ev, "PreToolUse") == 0) out->phase = PHASE_PRE;
    else if (strcmp(ev, "PostToolUse") == 0) out->phase = PHASE_POST;
    else out->phase = PHASE_OTHER;

    const char *err = str_or_empty(jobj_str(root, "error"));
    if (!err[0]) {
      out->exit_code = xstrdup("0");
    } else {
      char *cap = re_capture1(err, "exit status ([0-9]+)");
      out->exit_code = cap ? cap : xstrdup("1");
    }
    return true;
  }

  if (strcmp(harness, "droid") == 0) {
    const char *ev = str_or_empty(jobj_str(root, "hook_event_name"));
    const char *conv = str_or_empty(jobj_str(root, "session_id"));
    const JVal *ti = jobj_get(root, "tool_input");
    const char *cmd = str_or_empty(jobj_str(ti, "command"));
    const char *cwd = str_or_empty(jobj_str(root, "cwd"));
    char cmd_dig[33];
    digest32(cmd, cmd_dig);
    out->conversation = xstrdup(conv);
    out->command = xstrdup(cmd);
    out->cwd = xstrdup(cwd);
    out->key = make_key(conv, cmd_dig);
    if (strcmp(ev, "PreToolUse") == 0) out->phase = PHASE_PRE;
    else if (strcmp(ev, "PostToolUse") == 0) out->phase = PHASE_POST;
    else if (strcmp(ev, "SessionEnd") == 0) out->phase = PHASE_END;
    else out->phase = PHASE_OTHER;

    char *resp = jval_as_text(jobj_get(root, "tool_response"));
    char *cap = re_capture1(resp, "\\[Process exited with code (-?[0-9]+)\\]");
    free(resp);
    out->exit_code = cap ? cap : xstrdup("0");
    return true;
  }

  if (strcmp(harness, "cursor") == 0) {
    const char *ev = str_or_empty(jobj_str(root, "hook_event_name"));
    const char *conv = str_or_empty(jobj_str(root, "conversation_id"));
    const JVal *ti = jobj_get(root, "tool_input");
    const char *cmd = str_or_empty(jobj_str(ti, "command"));
    const char *cwd = jobj_str(ti, "working_directory");
    if (!cwd || !cwd[0]) cwd = str_or_empty(jobj_str(root, "cwd"));
    out->conversation = xstrdup(conv);
    out->command = xstrdup(cmd);
    out->cwd = xstrdup(cwd);
    out->key = make_key(conv, jobj_str(root, "tool_use_id"));
    if (strcmp(ev, "preToolUse") == 0) {
      out->phase = PHASE_PRE;
    } else if (strcmp(ev, "postToolUse") == 0) {
      out->phase = PHASE_POST;
      const char *to = jobj_str(root, "tool_output");
      JVal *parsed = to ? jparse(to) : NULL;
      const JVal *ec = jobj_get(parsed, "exitCode");
      if (ec && (ec->type == J_NUM || ec->type == J_STR) && ec->u.s[0]) {
        out->exit_code = xstrdup(ec->u.s);
      } else {
        out->exit_code = xstrdup("0");
      }
      jval_free(parsed);
    } else if (strcmp(ev, "postToolUseFailure") == 0) {
      out->phase = PHASE_POST;
      const char *ft = str_or_empty(jobj_str(root, "failure_type"));
      out->exit_code = xstrdup(strcmp(ft, "timeout") == 0 ? "124" : "1");
    } else {
      out->phase = PHASE_OTHER;
    }

    const JVal *dur = jobj_get(root, "duration");
    if (dur && (dur->type == J_NUM || dur->type == J_STR) && dur->u.s[0]) {
      char *end = NULL;
      errno = 0;
      long long ms = strtoll(dur->u.s, &end, 10);
      if (errno == 0 && end != dur->u.s && *end == '\0') {
        Buf db;
        buf_init(&db);
        buf_printf(&db, "%lld", ms * 1000000LL);
        out->duration = buf_take(&db);
      }
    }
    return true;
  }

  if (strcmp(harness, "crush") == 0) {
    const char *ev = str_or_empty(jobj_str(root, "hook_event_name"));
    const char *conv = str_or_empty(jobj_str(root, "session_id"));
    const JVal *ti = jobj_get(root, "tool_input");
    const char *cmd = str_or_empty(jobj_str(ti, "command"));
    const char *cwd = str_or_empty(jobj_str(root, "cwd"));
    out->conversation = xstrdup(conv);
    out->command = xstrdup(cmd);
    out->cwd = xstrdup(cwd);
    out->key = make_key(conv, jobj_str(root, "tool_use_id"));
    if (strcmp(ev, "PreToolUse") == 0) {
      out->phase = PHASE_PRE;
    } else if (strcmp(ev, "PostToolUse") == 0) {
      out->phase = PHASE_POST;
      char *resp = jval_as_text(jobj_get(root, "tool_response"));
      char *cap = re_capture1(resp, "Exit code (-?[0-9]+)[[:space:]]*$");
      if (cap) {
        out->exit_code = cap;
      } else if (strstr(resp, "Command was aborted before completion") != NULL) {
        out->exit_code = xstrdup("130");
      } else {
        out->exit_code = xstrdup("0");
      }
      free(resp);
    } else if (strcmp(ev, "PostToolUseFailure") == 0) {
      out->phase = PHASE_POST;
      out->exit_code = xstrdup("1");
    } else {
      out->phase = PHASE_OTHER;
    }
    return true;
  }

  fprintf(stderr, "atuin-port-hook: unknown harness '%s'\n", harness);
  return false;
}

static void free_parsed(ParsedHook *p) {
  free(p->conversation);
  free(p->command);
  free(p->cwd);
  free(p->key);
  free(p->exit_code);
  free(p->duration);
}

static void reply(const char *harness, Phase phase) {
  if (strcmp(harness, "agy") != 0) return;
  if (phase == PHASE_PRE) printf("{\"decision\":\"allow\"}\n");
  else if (phase == PHASE_POST) printf("{}\n");
  fflush(stdout);
}

static char *get_state_root(void) {
  const char *v = getenv("ATUIN_PORT_STATE");
  if (v && v[0]) return xstrdup(v);
  Buf b;
  buf_init(&b);
  const char *xdg = getenv("XDG_STATE_HOME");
  if (xdg && xdg[0]) {
    buf_printf(&b, "%s/atuin-port", xdg);
    return buf_take(&b);
  }
  const char *home = getenv("HOME");
  if (home && home[0]) {
    buf_printf(&b, "%s/.local/state/atuin-port", home);
    return buf_take(&b);
  }
  buf_put(&b, ".local/state/atuin-port");
  return buf_take(&b);
}

static bool run_atuin_start(const char *cwd, const char *harness, const char *command, char **out_id) {
  int pfd[2];
  if (pipe(pfd) != 0) return false;
  pid_t pid = fork();
  if (pid < 0) {
    close(pfd[0]);
    close(pfd[1]);
    return false;
  }
  if (pid == 0) {
    close(pfd[0]);
    if (dup2(pfd[1], STDOUT_FILENO) < 0) _exit(127);
    close(pfd[1]);
    int dn = open("/dev/null", O_RDWR);
    if (dn >= 0) {
      dup2(dn, STDIN_FILENO);
      dup2(dn, STDERR_FILENO);
      if (dn > 2) close(dn);
    }
    const char *dir = (cwd && cwd[0]) ? cwd : getenv("HOME");
    if (!dir || !dir[0] || chdir(dir) != 0) _exit(1);
    setenv("PWD", dir, 1);
    const char *argv[] = {
      ATUIN_BIN, "history", "start", "--author", harness, "--author-kind", "agent", "--", command, NULL
    };
    execvp(ATUIN_BIN, (char *const *)argv);
    _exit(127);
  }
  close(pfd[1]);
  size_t len = 0;
  char *out = read_fd_all(pfd[0], &len);
  close(pfd[0]);
  int st = 0;
  while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
  if (!out || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
    free(out);
    return false;
  }
  while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r' || out[len - 1] == ' ')) {
    out[--len] = '\0';
  }
  if (len == 0) {
    free(out);
    return false;
  }
  *out_id = out;
  return true;
}

static void run_atuin_end(const char *exit_code, const char *duration, const char *id) {
  pid_t pid = fork();
  if (pid < 0) return;
  if (pid == 0) {
    int dn = open("/dev/null", O_RDWR);
    if (dn >= 0) {
      dup2(dn, STDIN_FILENO);
      dup2(dn, STDOUT_FILENO);
      dup2(dn, STDERR_FILENO);
      if (dn > 2) close(dn);
    }
    const char *argv[10];
    int i = 0;
    argv[i++] = ATUIN_BIN;
    argv[i++] = "history";
    argv[i++] = "end";
    argv[i++] = "--exit";
    argv[i++] = (exit_code && exit_code[0]) ? exit_code : "0";
    if (duration && duration[0]) {
      argv[i++] = "--duration";
      argv[i++] = duration;
    }
    argv[i++] = id;
    argv[i] = NULL;
    execvp(ATUIN_BIN, (char *const *)argv);
    _exit(127);
  }
  int st = 0;
  while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
}

static long long now_monotonic_ns(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
  return (long long)ts.tv_sec * 1000000000LL + (long long)ts.tv_nsec;
}

static void read_state_lines(const char *path, char **id_out, char **conv_out, long long *start_ns_out) {
  *id_out = NULL;
  *conv_out = NULL;
  if (start_ns_out) *start_ns_out = 0;
  size_t len = 0;
  char *raw = read_file_all(path, &len);
  if (!raw) return;
  char *nl1 = strchr(raw, '\n');
  if (nl1) {
    *id_out = xstrdup_n(raw, (size_t)(nl1 - raw));
    char *s2 = nl1 + 1;
    char *nl2 = strchr(s2, '\n');
    if (nl2) {
      *conv_out = xstrdup_n(s2, (size_t)(nl2 - s2));
      if (start_ns_out) {
        char *s3 = nl2 + 1;
        *start_ns_out = strtoll(s3, NULL, 10);
      }
    } else {
      *conv_out = xstrdup(s2);
    }
  } else {
    *id_out = xstrdup(raw);
    *conv_out = xstrdup("");
  }
  free(raw);
}

static void wait_for_pending(const char *pending_path) {
  struct stat st;
  for (int tries = 0; tries < 500; tries++) {
    if (stat(pending_path, &st) != 0) return;
    struct timespec req = { 0, 2000000L };
    nanosleep(&req, NULL);
  }
}

static void spawn_atuin_start_async(const char *cwd, const char *harness, const char *command,
                                    const char *conversation, long long start_ns,
                                    const char *state_path, const char *pending_path) {
  int fd = open(pending_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return;
  close(fd);

  pid_t pid = fork();
  if (pid < 0) {
    unlink(pending_path);
    return;
  }
  if (pid > 0) return;

  setsid();
  int dn = open("/dev/null", O_RDWR);
  if (dn >= 0) {
    dup2(dn, STDIN_FILENO);
    dup2(dn, STDOUT_FILENO);
    dup2(dn, STDERR_FILENO);
    if (dn > 2) close(dn);
  }

  char *id = NULL;
  if (run_atuin_start(cwd, harness, command, &id)) {
    Buf tmp_b;
    buf_init(&tmp_b);
    buf_printf(&tmp_b, "%s.tmp.%ld", state_path, (long)getpid());
    FILE *fp = fopen(tmp_b.data, "w");
    if (fp) {
      fprintf(fp, "%s\n%s\n%lld\n", id, str_or_empty(conversation), start_ns);
      fclose(fp);
      rename(tmp_b.data, state_path);
    } else {
      unlink(tmp_b.data);
    }
    buf_free(&tmp_b);
    free(id);
  }
  unlink(pending_path);
  _exit(0);
}

static void record(const char *harness, const ParsedHook *p) {
  char *state_root = get_state_root();
  Buf dir_b, sess_src_b, state_b, pend_b;
  buf_init(&dir_b);
  buf_init(&sess_src_b);
  buf_init(&state_b);
  buf_init(&pend_b);
  buf_printf(&dir_b, "%s/%s", state_root, harness);
  buf_printf(&sess_src_b, "%s:%s", harness, str_or_empty(p->conversation));

  char key_dig[33], sess_dig[33];
  digest32(p->key, key_dig);
  digest32(sess_src_b.data, sess_dig);
  buf_printf(&state_b, "%s/%s", dir_b.data, key_dig);
  buf_printf(&pend_b, "%s/%s.pending", dir_b.data, key_dig);
  setenv("ATUIN_SESSION", sess_dig, 1);

  if (p->phase == PHASE_PRE) {
    if (p->command && p->command[0] && mkdir_p(dir_b.data)) {
      spawn_atuin_start_async(p->cwd, harness, p->command, p->conversation,
                              now_monotonic_ns(), state_b.data, pend_b.data);
    }
  } else if (p->phase == PHASE_POST) {
    wait_for_pending(pend_b.data);
    char *id = NULL, *conv = NULL;
    long long start_ns = 0;
    read_state_lines(state_b.data, &id, &conv, &start_ns);
    if (id) {
      unlink(state_b.data);
      if (id[0]) {
        const char *dur = p->duration;
        char dur_buf[32];
        if ((!dur || !dur[0]) && start_ns > 0) {
          long long elapsed = now_monotonic_ns() - start_ns;
          if (elapsed > 0) {
            snprintf(dur_buf, sizeof(dur_buf), "%lld", elapsed);
            dur = dur_buf;
          }
        }
        run_atuin_end(p->exit_code, dur, id);
      }
    }
    free(id);
    free(conv);
  } else if (p->phase == PHASE_END) {
    DIR *dp = opendir(dir_b.data);
    if (dp) {
      struct dirent *ent;
      while ((ent = readdir(dp)) != NULL) {
        size_t nlen = strlen(ent->d_name);
        if (nlen > 8 && strcmp(ent->d_name + nlen - 8, ".pending") == 0) {
          Buf pp;
          buf_init(&pp);
          buf_printf(&pp, "%s/%s", dir_b.data, ent->d_name);
          wait_for_pending(pp.data);
          buf_free(&pp);
        }
      }
      rewinddir(dp);
      while ((ent = readdir(dp)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        size_t nlen = strlen(ent->d_name);
        if (nlen > 8 && strcmp(ent->d_name + nlen - 8, ".pending") == 0) continue;
        Buf fpath;
        buf_init(&fpath);
        buf_printf(&fpath, "%s/%s", dir_b.data, ent->d_name);
        struct stat st;
        if (stat(fpath.data, &st) == 0 && S_ISREG(st.st_mode)) {
          char *open_id = NULL, *open_conv = NULL;
          long long start_ns = 0;
          read_state_lines(fpath.data, &open_id, &open_conv, &start_ns);
          if (open_conv && strcmp(open_conv, str_or_empty(p->conversation)) == 0) {
            if (open_id && open_id[0]) run_atuin_end("1", NULL, open_id);
            unlink(fpath.data);
          }
          free(open_id);
          free(open_conv);
        }
        buf_free(&fpath);
      }
      closedir(dp);
    }
  }

  free(state_root);
  buf_free(&dir_b);
  buf_free(&sess_src_b);
  buf_free(&state_b);
  buf_free(&pend_b);
}

int main(int argc, char **argv) {
  if (argc < 2 || !argv[1][0]) {
    fprintf(stderr, "usage: atuin-port-hook agy|droid|cursor|crush\n");
    return 1;
  }
  const char *harness = argv[1];
  size_t len = 0;
  char *payload = read_fd_all(STDIN_FILENO, &len);
  JVal *root = jparse(payload);
  ParsedHook parsed;
  bool ok = parse_hook(harness, root, &parsed);
  if (ok) {
    reply(harness, parsed.phase);
    record(harness, &parsed);
  }
  free_parsed(&parsed);
  jval_free(root);
  free(payload);
  return 0;
}
