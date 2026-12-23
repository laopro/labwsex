/* msg.c: labwc-msg, manda una orden a labwc-shell por su fifo (solo libc: cada tecla cuesta lo minimo) */
/* Si la barra no esta corriendo no hace nada. --watch: vigilante que la reabre si se cae. uso: labwc-msg menu ... */
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* labwc-msg --watch /ruta/labwc-shell: el vigilante. Si la barra falla la vuelve a abrir en 1 s; termina con la sesion
 * (salida 0). Vive aqui porque este programa solo carga libc: esperar no cuesta la memoria de la barra entera. */
static pid_t child;
static void forward(int sig) { if (child > 0) kill(child, sig); _exit(0); }
static int watch(char *program) {
  signal(SIGTERM, forward); signal(SIGINT, forward); signal(SIGHUP, forward);
  for (int fast = 0;;) {
    time_t t0 = time(NULL);
    child = fork();
    if (child < 0) return 1;
    if (child == 0) {
      if (fast >= 3) setenv("LABWC_SAFE_MODE", "1", 1);
      setenv("LABWC_SHELL_CHILD", "1", 1);
      signal(SIGTERM, SIG_DFL); signal(SIGINT, SIG_DFL); signal(SIGHUP, SIG_DFL);
      execl(program, program, (char *)NULL);
      _exit(127);
    }
    int st;
    while (waitpid(child, &st, 0) < 0) if (errno != EINTR) return 1;
    child = 0;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 75) execl(program, program, (char *)NULL); /* recargar: con el entorno original */
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) return 0;
    fast = time(NULL) - t0 < 5 ? fast + 1 : 0;
    if (fast >= 10) return 1; /* falla al arrancar una y otra vez: no insistir */
    sleep(1);
  }
}

int main(int argc, char **argv) {
  if (argc == 3 && !strcmp(argv[1], "--watch")) return watch(argv[2]);
  const char *rt = getenv("XDG_RUNTIME_DIR");
  char p[PATH_MAX], b[512];
  snprintf(p, sizeof p, "%s/labwc-shell.fifo", rt && *rt ? rt : "/tmp");
  int n = 0;
  for (int i = 1; i < argc; i++) {
    int written = snprintf(b + n, sizeof b - n, "%s%s", i > 1 ? " " : "", argv[i]);
    if (written < 0 || written >= 256 - n) return 2;
    n += written;
  }
  if (argc < 2) n = snprintf(b, sizeof b, "close");
  b[n++] = '\n';
  int fd = open(p, O_WRONLY | O_NONBLOCK | O_CLOEXEC); /* sin barra (nadie leyendo): falla y no se queda esperando */
  if (fd < 0) return 1; /* 1: no hay barra (los scripts usan su plan B) */
  ssize_t w = write(fd, b, n);
  close(fd);
  return w == n ? 0 : 1;
}
