/* core/util.c: rutas, leer y guardar archivos, reloj y temporizadores */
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
char *read_in(const char *dir, const char *name) {
  char *p = path_join(dir, name), *s = read_file(p, NULL);
  free(p);
  return s;
}
char *line_of(const char *dir, const char *name) {
  char *s = read_in(dir, name);
  if (s) s[strcspn(s, "\r\n")] = 0;
  return s;
}
/* guardar sin dejar nunca un archivo a medias: se escribe RUTA.tmp y al final toma el lugar del bueno */
FILE *save_begin(const char *path) {
  char t[PATH_MAX];
  snprintf(t, sizeof t, "%s.tmp", path);
  int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
  return fd < 0 ? NULL : fdopen(fd, "w");
}
bool save_end(FILE *f, const char *path, bool ok) {
  char t[PATH_MAX];
  snprintf(t, sizeof t, "%s.tmp", path);
  if (!f) return false;
  ok &= !ferror(f);
  ok &= !fclose(f);
  ok = ok && !rename(t, path);
  if (!ok) unlink(t);
  return ok;
}
bool save_text(const char *path, const char *text) {
  FILE *f = save_begin(path);
  if (f) fputs(text, f);
  return save_end(f, path, true);
}
bool save_cfg(const char *name, const char *text) {
  char *p = path_join(G.cfg, name);
  bool ok = save_text(p, text);
  free(p);
  return ok;
}
char xml_entity(const char **s) { /* "&amp;..." -> '&' y avanza; 0 si ahi no hay una */
  static const char *const E[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&#39;", "'"}, {"&nbsp;", " "}};
  for (size_t i = 0; i < sizeof E / sizeof *E; i++)
    if (!strncmp(*s, E[i][0], strlen(E[i][0]))) { *s += strlen(E[i][0]); return E[i][1][0]; }
  return 0;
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
/* manda s por fd y lo cierra, sin trabar la barra si el otro lee despacio (o es ella misma pegando) */
typedef struct { char *s; size_t n, at; } Send;
static int send_more(sd_event_source *src, int fd, uint32_t ev, void *u) {
  Send *o = u;
  ssize_t w = 0;
  while (o->at < o->n && (w = write(fd, o->s + o->at, o->n - o->at)) > 0) o->at += w;
  if (o->at < o->n && w < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
  sd_event_source_disable_unref(src);
  close(fd);
  free(o->s); free(o);
  return 0;
}
void fd_send(int fd, const char *s) {
  Send *o = calloc(1, sizeof *o);
  sd_event_source *src = NULL;
  if (o) { o->s = strdup(s); o->n = o->s ? strlen(s) : 0; }
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  if (!o || sd_event_add_io(G.ev, &src, fd, EPOLLOUT, send_more, o) < 0) { close(fd); if (o) free(o->s); free(o); }
}
