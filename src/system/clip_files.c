/* system/clip_files.c: copiar, cortar y pegar archivos; propiedades de un archivo */
#include "system/system.h"

typedef struct { char *gnome, *uris, *text; bool cut; } FileClip;
static void fsrc_send(void *d, struct ext_data_control_source_v1 *src, const char *mime, int fd) {
  FileClip *c = d;
  const char *s = !strcmp(mime, "x-special/gnome-copied-files") ? c->gnome : !strcmp(mime, "text/uri-list") ? c->uris
                : !strcmp(mime, "application/x-kde-cutselection") ? (c->cut ? "1" : "0") : !strcmp(mime, MARK) ? "" : c->text;
  for (size_t n = strlen(s); n;) {
    ssize_t w = write(fd, s, n);
    if (w <= 0) break;
    s += w; n -= w;
  }
  close(fd);
}
static void fsrc_cancelled(void *d, struct ext_data_control_source_v1 *src) {
  FileClip *c = d;
  free(c->gnome); free(c->uris); free(c->text); free(c);
  ext_data_control_source_v1_destroy(src);
}
static const struct ext_data_control_source_v1_listener FSRC_EV = {fsrc_send, fsrc_cancelled};
static void str_append(char **s, size_t *n, const char *a, size_t k) {
  *s = realloc(*s, *n + k + 1);
  memcpy(*s + *n, a, k);
  *n += k;
  (*s)[*n] = 0;
}
#define URI_MAX (4096 * 3 + 8)
static size_t uri_put(char *u, const char *path) { /* "file:///a%20b"; sin el 0 final */
  size_t k = 7;
  memcpy(u, "file://", 7);
  for (const unsigned char *p = (const unsigned char *)path; *p && k < URI_MAX - 4; p++)
    if (isalnum(*p) || strchr("/-._~", *p)) u[k++] = *p;
    else k += sprintf(u + k, "%%%02X", *p);
  return k;
}
void clip_files(char *const *paths, int n, bool cut) {
  if (!clip_dev || !n) return;
  size_t total = 4;
  for (int i = 0; i < n; i++) {
    total += 9;
    for (const unsigned char *p = (const unsigned char *)paths[i]; *p; p++)
      total += isalnum(*p) || strchr("/-._~", *p) ? 1 : 3;
    if (total > (1 << 20)) {
      notify_local("Files", "dialog-error", "Too many files", "Copy fewer files at a time.");
      return;
    }
  }
  FileClip *c = calloc(1, sizeof *c);
  size_t gl = 0, ul = 0, tl = 0;
  c->cut = cut;
  str_append(&c->gnome, &gl, cut ? "cut" : "copy", cut ? 3 : 4);
  for (int i = 0; i < n; i++) {
    char u[URI_MAX];
    size_t k = uri_put(u, paths[i]);
    str_append(&c->gnome, &gl, "\n", 1); str_append(&c->gnome, &gl, u, k);
    str_append(&c->uris, &ul, u, k); str_append(&c->uris, &ul, "\r\n", 2);
    if (i) str_append(&c->text, &tl, "\n", 1);
    str_append(&c->text, &tl, paths[i], strlen(paths[i]));
  }
  struct ext_data_control_source_v1 *src = ext_data_control_manager_v1_create_data_source(G.dctl);
  ext_data_control_source_v1_add_listener(src, &FSRC_EV, c);
  static const char *const T[] = {"x-special/gnome-copied-files", "text/uri-list", "application/x-kde-cutselection",
                                  "text/plain;charset=utf-8", "text/plain", "UTF8_STRING", MARK, NULL};
  for (int i = 0; T[i]; i++) if (cut || i != 2) ext_data_control_source_v1_offer(src, T[i]);
  ext_data_control_device_v1_set_selection(clip_dev, src);
  if (clip_restore_timer) { sd_event_source_disable_unref(clip_restore_timer); clip_restore_timer = NULL; }
}

/* pegar: se lee la lista de archivos del portapapeles y se copian (o mueven, si eran cortados) a la carpeta */
typedef struct { char *dir, *buf; size_t n; bool gnome, dnd, move; struct wl_data_offer *offer; } Paste;
static int hexv(int c) { return isdigit(c) ? c - '0' : isxdigit(c) ? (tolower(c) - 'a' + 10) : -1; }
static char *uri_path(const char *u, size_t len) { /* file:///a%20b -> /a b */
  if (len < 8 || strncmp(u, "file://", 7)) return NULL;
  u += 7; len -= 7;
  const char *sl = memchr(u, '/', len); /* file://host/ruta */
  if (!sl) return NULL;
  len -= sl - u; u = sl;
  char *r = malloc(len + 1), *o = r;
  for (size_t i = 0; i < len; i++)
    if (u[i] == '%' && i + 2 < len && hexv(u[i + 1]) >= 0 && hexv(u[i + 2]) >= 0) { *o++ = hexv(u[i + 1]) * 16 + hexv(u[i + 2]); i += 2; }
    else *o++ = u[i];
  *o = 0;
  return r;
}
static char *free_name(const char *dir, const char *base, bool same) { /* como Windows: "a - Copy.txt", "a - Copy (2).txt" */
  char *p = path_join(dir, base);
  if (!same && access(p, F_OK)) return p;
  const char *dot = strrchr(base, '.');
  int stem = dot && dot != base ? (int)(dot - base) : (int)strlen(base);
  for (int i = 1; i < 1000; i++) {
    char nm[512];
    if (i == 1) snprintf(nm, sizeof nm, "%.*s - Copy%s", stem, base, base + stem);
    else snprintf(nm, sizeof nm, "%.*s - Copy (%d)%s", stem, base, i, base + stem);
    free(p);
    p = path_join(dir, nm);
    if (access(p, F_OK)) return p;
  }
  free(p);
  return NULL;
}
/* si algo fallo (sin espacio, sin permiso...) se avisa: antes se quedaba callado */
void file_errors(const char *out, const char *what) {
  if (!out || !*out) return;
  int n = 0;
  for (const char *p = out; *p; p++) n += *p == '\n';
  char first[256], *o = first;
  const char *p = out, *end = out + strcspn(out, "\n");
  if (end - p > 4 && p[2] == ':' && p[3] == ' ') p += 4; /* "cp: ", "mv: " */
  if (!strncmp(p, "file://", 7)) { const char *c = strstr(p, ": "); if (c && c < end) p = c + 2; } /* gio: "file:///x: ..." */
  while (p < end && o < first + sizeof first - 1) { /* '/ruta/larga/archivo.txt' -> 'archivo.txt' */
    if (*p == '\'' && p[1] == '/') {
      const char *q = memchr(p + 1, '\'', end - p - 1);
      if (q) { const char *b = p + 1; for (const char *x = b; x < q; x++) if (*x == '/') b = x + 1; p = b; *o++ = '\''; continue; }
    }
    if (*p == '/' && p > out && p[-1] == ' ') { /* gio: "... file /ruta/x.txt: razon" */
      const char *q = strstr(p, ": ");
      if (!q || q > end) q = end;
      const char *b = p;
      for (const char *x = p; x < q; x++) if (*x == '/') b = x + 1;
      p = b;
    }
    *o++ = *p++;
  }
  *o = 0;
  char body[320];
  if (n > 1) snprintf(body, sizeof body, "%s (and %d more)", first, n - 1);
  else snprintf(body, sizeof body, "%s", first);
  notify_local("Files", "dialog-error", what, body);
}
static void paste_do(Paste *P) {
  char *s = P->buf ? P->buf : (char *)"";
  bool cut = false;
  if (P->gnome) { cut = !strncmp(s, "cut", 3); s += strcspn(s, "\n"); }
  UndoOp *op[2] = {NULL}; /* lo que se copia y lo que se mueve */
  struct stat ds, ss;
  bool dok = !stat(P->dir, &ds);
  for (char *ln = s; *ln;) {
    size_t k = strcspn(ln, "\r\n");
    char *src = uri_path(ln, k);
    ln += k; ln += strspn(ln, "\r\n");
    if (!src) continue;
    const char *base = strrchr(src, '/');
    base = base && base[1] ? base + 1 : NULL;
    char *par = base ? strndup(src, base - 1 - src) : NULL;
    bool same = par && !strcmp(*par ? par : "/", P->dir);
    free(par);
    if (P->dnd && same) desk_drop_place(P->dir, base); /* ya estaba en el Escritorio: solo cambia de casilla */
    char *dst = base && !((cut || P->dnd) && same) ? free_name(P->dir, base, same) : NULL; /* soltar en su misma carpeta: nada */
    size_t sl = strlen(src);
    if (dst && !(!strncmp(P->dir, src, sl) && (P->dir[sl] == '/' || !P->dir[sl]))) { /* en si misma: nada */
      /* arrastrado: como Windows, dentro del mismo disco se mueve y desde otro (una USB) se copia */
      bool mv = cut || (P->move && dok && !lstat(src, &ss) && ss.st_dev == ds.st_dev);
      if (!op[mv]) op[mv] = undo_new(mv ? U_MOVE : U_COPY);
      undo_pair(op[mv], src, dst);
      if (P->dnd) desk_drop_place(P->dir, strrchr(dst, '/') + 1);
    }
    free(src); free(dst);
  }
  for (int i = 0; i < 2; i++) if (op[i]) undo_do(op[i]);
}
static int paste_read(sd_event_source *es, int fd, uint32_t ev, void *u) {
  Paste *P = u;
  char b[4096];
  ssize_t k = read(fd, b, sizeof b);
  if (k > 0 && P->n + k <= (1 << 20)) { str_append(&P->buf, &P->n, b, k); return 0; }
  if (k < 0 && errno == EAGAIN) return 0;
  if (!k) paste_do(P);
  else notify_local("Files", "dialog-error", "Could not paste files", "The file list is too large or incomplete.");
  if (P->offer) { /* hasta ahora: si se avisa antes de leer, GTK (Thunar) da el arrastre por acabado y no manda nada */
    if (k >= 0) wl_data_offer_finish(P->offer);
    wl_data_offer_destroy(P->offer);
  }
  sd_event_source_disable_unref(es);
  close(fd);
  free(P->buf); free(P->dir); free(P);
  return 0;
}
bool clip_has_files(void) { return clip_offer && (offer_has(clip_offer, "x-special/gnome-copied-files") || offer_has(clip_offer, "text/uri-list")); }
/* lee una lista de archivos (text/uri-list o la de GNOME) de fd y los copia a dir; se queda con fd */
static void files_read(int fd, const char *dir, bool gnome, struct wl_data_offer *offer, bool move) {
  Paste *P = calloc(1, sizeof *P);
  P->dir = strdup(dir); P->gnome = gnome; P->dnd = offer; P->offer = offer; P->move = move;
  sd_event_add_io(G.ev, NULL, fd, EPOLLIN, paste_read, P);
}
void files_receive(int fd, const char *dir, struct wl_data_offer *offer, bool move) { files_read(fd, dir, false, offer, move); }
void clip_paste_files(const char *dir) {
  if (!clip_has_files()) return;
  bool g = offer_has(clip_offer, "x-special/gnome-copied-files");
  int p[2];
  if (pipe2(p, O_CLOEXEC | O_NONBLOCK)) return;
  ext_data_control_offer_v1_receive(clip_offer->o, g ? "x-special/gnome-copied-files" : "text/uri-list", p[1]);
  wl_display_flush(G.dpy);
  close(p[1]);
  files_read(p[0], dir, g, NULL, false);
}
/* "file:///a%20b\r\n..." para arrastrar o copiar */
char *file_uris(char *const *paths, int n) {
  char *r = NULL;
  size_t rl = 0;
  for (int i = 0; i < n; i++) {
    char u[URI_MAX];
    size_t k = uri_put(u, paths[i]);
    str_append(&r, &rl, u, k); str_append(&r, &rl, "\r\n", 2);
  }
  return r ? r : strdup("");
}
/* Propiedades de un archivo: la ventana de Thunar (por D-Bus; Thunar se abre solo si no estaba). NULL = Papelera */
static int props_reply(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (sd_bus_message_is_method_error(m, NULL)) notify_local("Files", "dialog-error", "Properties", "Thunar is needed to show properties");
  return 0;
}
bool file_properties_ok(void) {
  static int ok = -1;
  if (ok < 0) { char *p = cliphist_found("thunar"); ok = p != NULL; free(p); }
  return ok;
}
void file_properties(const char *path) {
  if (!G.user) return;
  char *u = path ? file_uris((char *const *)&path, 1) : strdup("trash:///");
  char *nl = strchr(u, '\r');
  if (nl) *nl = 0;
  sd_bus_call_method_async(G.user, NULL, "org.xfce.FileManager", "/org/xfce/FileManager", "org.xfce.FileManager", "DisplayFileProperties",
                           props_reply, NULL, "sss", u, "", "");
  free(u);
}
