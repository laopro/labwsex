/* bar/brightness.c: teclas de brillo de pantalla y teclado */
#include "bar/bar.h"

char *led_paths[8];
int nleds;
int brightness_step(int dir) {
  int pct = -1;
  DIR *d = opendir("/sys/class/backlight");
  struct dirent *e;
  while (d && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    char p[300];
    snprintf(p, sizeof p, "/sys/class/backlight/%s/max_brightness", e->d_name);
    char *m = first_line(p);
    snprintf(p, sizeof p, "/sys/class/backlight/%s/brightness", e->d_name);
    char *c = first_line(p);
    if (m && c) {
      long max = atol(m), cur = atol(c), step = MAX(1, max * 5 / 100);
      long v = CLAMP(cur + dir * step, 1, max);
      sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
                               "SetBrightness", NULL, NULL, "ssu", "backlight", e->d_name, (uint32_t)v);
      pct = (int)((v * 100 + max / 2) / max);
    }
    free(m); free(c);
    break;
  }
  if (d) closedir(d);
  return pct;
}
