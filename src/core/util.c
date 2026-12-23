/* core/util.c: rutas, leer archivos, reloj y temporizadores */
#include "core/core.h"

char *term_path;
char *path_join(const char *a, const char *b) {
  char *r;
  if (asprintf(&r, "%s/%s", a, b) < 0) abort();
  return r;
}
char *xdg_dir(const char *var, const char *def) {
  const char *x = getenv(var);
  return x && *x ? strdup(x) : path_join(G.home, def);
}
char *data_dirs(bool home) {
  const char *dd = getenv("XDG_DATA_DIRS");
  char *h = home ? xdg_dir("XDG_DATA_HOME", ".local/share") : NULL, *r = NULL;
  if (asprintf(&r, "%s%s%s", h ? h : "", h ? ":" : "", dd && *dd ? dd : "/usr/local/share:/usr/share") < 0) r = strdup("");
  free(h);
  return r;
}
char *cache_file(const char *name) {
  char *base = xdg_dir("XDG_CACHE_HOME", ".cache"), *dir = path_join(base, "labwc-shell"), *p = path_join(dir, name);
  mkdir(base, 0700); mkdir(dir, 0700);
  free(base); free(dir);
  return p;
}
char *read_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "re");
  if (!f) return NULL;
  size_t cap = 256, n = 0, k;
  char *s = malloc(cap);
  if (!s) { fclose(f); return NULL; }
  while ((k = fread(s + n, 1, cap - n - 1, f)) > 0) {
    n += k;
    if (n + 1 >= cap) {
      char *next = cap < (16u << 20) ? realloc(s, cap * 2) : NULL;
      if (!next) { free(s); fclose(f); return NULL; }
      s = next; cap *= 2;
    }
  }
  fclose(f);
  s[n] = 0;
  if (len) *len = n;
  return s;
}
bool proc_running(const char *comm) {
  DIR *d = opendir("/proc");
  struct dirent *e;
  bool found = false;
  char p[64], buf[32];
  while (d && !found && (e = readdir(d))) {
    if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
    snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) continue;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n > 0) {
      buf[n] = 0;
      buf[strcspn(buf, "\n")] = 0;
      found = !strcmp(buf, comm);
    }
  }
  if (d) closedir(d);
  return found;
}
uint64_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000ull + t.tv_nsec / 1000000;
}
sd_event_source *timer_after(uint64_t ms, sd_event_time_handler_t fn, void *data) {
  sd_event_source *s = NULL;
  uint64_t now;
  sd_event_now(G.ev, CLOCK_MONOTONIC, &now);
  sd_event_add_time(G.ev, &s, CLOCK_MONOTONIC, now + ms * 1000, 10000, fn, data);
  return s;
}
