/* system/logind.c: pedirle cosas a systemd-logind: brillo e impedir que suspenda o apague */
#include "system/system.h"

#define LOGIND "org.freedesktop.login1", "/org/freedesktop/login1"
/* cambiar el brillo no espera respuesta: por un momento, leerlo daria el de antes */
static struct { char dev[64]; long v; uint64_t at; } sent;
/* primera pantalla con brillo ajustable: su nombre, su maximo y el valor actual (-1: no hay) */
long backlight_get(char *dev, size_t n, long *max) {
  DIR *d = opendir("/sys/class/backlight");
  struct dirent *e;
  long cur = -1;
  *max = 0;
  while (d && cur < 0 && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    char p[300];
    snprintf(p, sizeof p, "/sys/class/backlight/%s", e->d_name);
    char *c = line_of(p, "brightness"), *m = line_of(p, "max_brightness");
    if (c && m && (*max = atol(m)) > 0) { cur = atol(c); snprintf(dev, n, "%s", e->d_name); }
    free(c); free(m);
  }
  if (d) closedir(d);
  return cur >= 0 && sent.at && now_ms() - sent.at < 300 && !strcmp(sent.dev, dev) ? sent.v : cur;
}
void backlight_set(const char *dev, long v) {
  snprintf(sent.dev, sizeof sent.dev, "%s", dev);
  sent.v = v;
  sent.at = now_ms();
  sd_bus_call_method_async(G.sys, NULL, LOGIND "/session/auto", "org.freedesktop.login1.Session", "SetBrightness", NULL, NULL, "ssu", "backlight",
      dev, (uint32_t)v);
}
int logind_call(const char *method, sd_bus_message **r) {
  return G.sys ? sd_bus_call_method(G.sys, LOGIND, "org.freedesktop.login1.Manager", method, NULL, r, "") : -1;
}
int logind_inhibit(const char *what, const char *why, const char *mode) { /* dura mientras el archivo devuelto siga abierto */
  sd_bus_message *r = NULL;
  int fd, own = -1;
  if (G.sys && sd_bus_call_method(G.sys, LOGIND, "org.freedesktop.login1.Manager", "Inhibit", NULL, &r, "ssss", what, "labwc", why, mode) >= 0 &&
      sd_bus_message_read(r, "h", &fd) > 0)
    own = fcntl(fd, F_DUPFD_CLOEXEC, 3);
  sd_bus_message_unref(r);
  return own;
}
