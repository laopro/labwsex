/* labwc-msg: manda una orden a labwc-shell (lo que antes hacia el script "panel" con sh + pgrep).
 * Si la barra no esta corriendo no hace nada. uso: labwc-msg menu | labwc-msg pane vol | ... */
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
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
