/* core/process.c: abrir programas (spawn*), leer su salida (capture sin esperar, run_out esperando) y saber cuando acaban */
#include "core/core.h"

typedef struct Child {
  struct Child *next;
  pid_t pid;
  void (*fn)(int status, void *data);
  void *data;
} Child;
static Child *children;

/* abre un programa. -1 = /dev/null (stderr: el de la barra). own: en su propia sesion, para que viva aparte de la barra */
static pid_t start(const char *const argv[], int in, int out, bool quiet, bool own) {
  posix_spawnattr_t a;
  posix_spawn_file_actions_t fa;
  sigset_t none;
  sigemptyset(&none);
  posix_spawnattr_init(&a);
  posix_spawnattr_setsigmask(&a, &none);
  posix_spawnattr_setflags(&a, POSIX_SPAWN_SETSIGMASK | (own ? POSIX_SPAWN_SETSID : 0));
  posix_spawn_file_actions_init(&fa);
  if (in >= 0) posix_spawn_file_actions_adddup2(&fa, in, 0);
  else posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  if (out >= 0) posix_spawn_file_actions_adddup2(&fa, out, 1);
  else posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
  if (quiet) posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
  pid_t pid = -1;
  if (posix_spawnp(&pid, argv[0], &fa, &a, (char *const *)argv, environ)) pid = -1;
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&a);
  return pid;
}
pid_t spawn(const char *const argv[], int in_fd) { return start(argv, in_fd, -1, false, true); }
pid_t spawn_out(const char *const argv[], int out_fd) { return start(argv, -1, out_fd, false, true); }
pid_t spawn_pipe(const char *const argv[], int *fd) {
  int p[2];
  if (pipe2(p, O_CLOEXEC)) return -1;
  pid_t pid = start(argv, -1, p[1], true, false);
  close(p[1]);
  if (pid < 0) close(p[0]); else *fd = p[0];
  return pid;
}
pid_t spawn_sh(const char *cmd) {
  const char *v[] = {"/bin/sh", "-c", cmd, NULL};
  return spawn(v, -1);
}
static void child_watch(pid_t pid, void (*fn)(int, void *), void *data) {
  Child *c = calloc(1, sizeof *c);
  c->pid = pid; c->fn = fn; c->data = data; c->next = children; children = c;
}
int on_sigchld(sd_event_source *s, const struct signalfd_siginfo *si, void *u) {
  int st;
  pid_t pid;
  while ((pid = waitpid(-1, &st, WNOHANG)) > 0)
    for (Child **p = &children; *p; p = &(*p)->next)
      if ((*p)->pid == pid) {
        Child *c = *p;
        *p = c->next;
        c->fn(st, c->data);
        free(c);
        break;
      }
  return 0;
}
void wait_child(pid_t pid, void (*fn)(int, void *), void *data) { if (pid > 0) child_watch(pid, fn, data); }

typedef struct {
  CaptureFn fn;
  BinaryFn binary;
  void *data;
  char *out;
  size_t n;
} Cap;
static int cap_read(sd_event_source *s, int fd, uint32_t ev, void *u) {
  Cap *c = u;
  char b[4096];
  ssize_t k = read(fd, b, sizeof b);
  if (k > 0 && c->n + k <= (c->binary ? 8u << 20 : 1u << 20)) {
    c->out = realloc(c->out, c->n + k + 1);
    memcpy(c->out + c->n, b, k);
    c->n += k;
    c->out[c->n] = 0;
    return 0;
  }
  if (k < 0 && errno == EAGAIN) return 0;
  if (c->binary) c->binary(c->out, k == 0 ? c->n : 0, c->data);
  else c->fn(c->out ? c->out : "", 0, c->data);
  free(c->out); free(c);
  sd_event_source_disable_unref(s);
  close(fd);
  return 0;
}
static void capture_start(const char *const argv[], CaptureFn fn, BinaryFn binary, void *data) {
  int fd;
  if (spawn_pipe(argv, &fd) < 0) goto fail;
  fcntl(fd, F_SETFL, O_NONBLOCK);
  Cap *c = calloc(1, sizeof *c);
  c->fn = fn; c->data = data; c->binary = binary;
  if (sd_event_add_io(G.ev, NULL, fd, EPOLLIN, cap_read, c) >= 0) return;
  free(c);
  close(fd);
fail:
  if (binary) binary(NULL, 0, data);
  else fn("", -1, data);
}
void capture(const char *const argv[], CaptureFn fn, void *data) {
  capture_start(argv, fn, NULL, data);
}
void capture_binary(const char *const argv[], BinaryFn fn, void *data) {
  capture_start(argv, NULL, fn, data);
}

/* ejecuta y devuelve la salida (para datos que llegan en milisegundos al abrir el panel) */
char *run_out(const char *const argv[]) { return run_out_len(argv, NULL); }
char *run_out_len(const char *const argv[], size_t *outlen) {
  int fd;
  pid_t pid = spawn_pipe(argv, &fd);
  if (pid < 0) return NULL;
  size_t n = 0, cap = 4096;
  char *b = malloc(cap);
  ssize_t k;
  uint64_t end = now_ms() + 3000;
  for (;;) { /* 3 s como mucho: un programa trabado no congela la barra */
    int64_t left = (int64_t)(end - now_ms());
    struct pollfd pf = {fd, POLLIN, 0};
    int pr = left > 0 ? poll(&pf, 1, (int)left) : 0;
    if (pr < 0 && errno == EINTR) continue;
    if (pr <= 0) { kill(pid, SIGKILL); break; }
    if ((k = read(fd, b + n, cap - n - 1)) <= 0) break;
    n += k;
    if (cap - n < 512) b = realloc(b, cap *= 2);
  }
  close(fd);
  b[n] = 0;
  if (outlen) *outlen = n;
  while (waitpid(pid, NULL, 0) < 0 && errno == EINTR);
  return b;
}
