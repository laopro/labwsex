/* launcher/clips.c: historial del portapapeles (Win+V): leerlo, miniaturas, usar, borrar y fijar */
#include "launcher/launcher.h"
#include <fnmatch.h>

static uintptr_t clip_epoch;
static int thumb_index = -1;
bool clip_loading;
static char *pins_dir(void) { /* los anclados, un archivo cada uno */
  char *base = xdg_dir("XDG_DATA_HOME", ".local/share"), *d = path_join(base, "labwc-clip"), *p = path_join(d, "pins");
  mkdir(d, 0700); mkdir(p, 0700);
  free(base); free(d);
  return p;
}
void clips_free(void) {
  clip_epoch++;
  thumb_index = -1;
  clip_loading = false;
  for (int i = 0; i < L.nclips; i++) {
    free(L.clips[i].text); free(L.clips[i].line);
    if (L.clips[i].thumb) pixman_image_unref(L.clips[i].thumb);
  }
  free(L.clips); L.clips = NULL; L.nclips = 0;
  free(L.idx); L.idx = NULL; L.nidx = 0;
}
typedef struct { char *path; struct timespec modified; } PinFile;
static int cmp_mtime(const void *a, const void *b) {
  const PinFile *x = a, *y = b;
  if (x->modified.tv_sec != y->modified.tv_sec)
    return x->modified.tv_sec < y->modified.tv_sec ? 1 : -1;
  return (y->modified.tv_nsec > x->modified.tv_nsec) - (y->modified.tv_nsec < x->modified.tv_nsec);
}
static Clip *clip_add(void) {
  L.clips = realloc(L.clips, (L.nclips + 1) * sizeof *L.clips);
  Clip *c = &L.clips[L.nclips++];
  memset(c, 0, sizeof *c);
  return c;
}
static void pins_read(void) { /* anclados primero, el mas nuevo arriba */
  char *pd = pins_dir();
  DIR *d = opendir(pd);
  struct dirent *e;
  PinFile *files = NULL;
  int nf = 0, cap = 0;
  while (d && (e = readdir(d))) {
    struct stat st;
    if (e->d_name[0] == '.' || fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) continue;
    if (nf == cap) {
      cap = cap ? cap * 2 : 16;
      PinFile *next = reallocarray(files, cap, sizeof *next);
      if (!next) break;
      files = next;
    }
    files[nf++] = (PinFile){path_join(pd, e->d_name), st.st_mtim};
  }
  if (d) closedir(d);
  free(pd);
  if (nf > 1) qsort(files, nf, sizeof *files, cmp_mtime);
  for (int i = 0; i < nf; i++) {
    Clip *c = clip_add();
    c->pin = true;
    c->line = files[i].path;
    size_t n = strlen(c->line);
    c->image = n > 4 && !strcmp(c->line + n - 4, ".png");
    char t[220] = "Pinned image";
    if (!c->image) {
      memset(t, 0, sizeof t);
      int fd = open(c->line, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
      if (fd >= 0) { if (read(fd, t, sizeof t - 1) < 0) t[0] = 0; close(fd); }
    }
    c->text = strdup(t);
  }
  free(files);
}
static void clip_listed(const char *text, int status, void *token) {
  if ((uintptr_t)token != clip_epoch) return;
  clips_free();
  pins_read();
  char *out = strdup(text), *rest = out, *l;
  while ((l = strsep(&rest, "\n"))) {
    char *t = strchr(l, '\t');
    if (!t++) continue;
    Clip *c = clip_add();
    c->line = strdup(l);
    c->image = !strncmp(t, "[[ binary data ", 15);
    int w, h;
    char size[32] = "Image";
    if (c->image) for (char *k = t; (k = strchr(k, ' ')); k++) /* "[[ binary data 120 KiB png 1920x1080 ]]" */
      if (sscanf(k, " %dx%d", &w, &h) == 2) snprintf(size, sizeof size, "Image %dx%d", w, h);
    c->text = strdup(c->image ? size : t);
  }
  free(out);
  clips_filter();
}
void clips_load(void) { /* lo de antes se queda a la vista hasta que llega la lista nueva */
  clip_loading = true;
  const char *a[] = {"cliphist", "list", NULL};
  capture(a, clip_listed, (void *)clip_epoch);
}
static pixman_image_t *trim(pixman_image_t *im) { /* quitar el marco transparente (las miniaturas vienen en un cuadrado) */
  if (!im) return NULL;
  int w = pixman_image_get_width(im), h = pixman_image_get_height(im), st = pixman_image_get_stride(im) / 4;
  uint32_t *d = pixman_image_get_data(im);
  int x0 = w, y0 = h, x1 = -1, y1 = -1;
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (d[y * st + x] >> 24) { x0 = MIN(x0, x); x1 = MAX(x1, x); y0 = MIN(y0, y); y1 = MAX(y1, y); }
  if (x1 < 0 || (x0 == 0 && y0 == 0 && x1 == w - 1 && y1 == h - 1)) return im;
  pixman_image_t *o = pixman_image_create_bits(PIXMAN_a8r8g8b8, x1 - x0 + 1, y1 - y0 + 1, NULL, 0);
  pixman_image_composite32(PIXMAN_OP_SRC, im, NULL, o, x0, y0, 0, 0, 0, 0, x1 - x0 + 1, y1 - y0 + 1);
  pixman_image_unref(im);
  return o;
}
/* A short-lived decoder returns tightly packed ARGB rows. */
int clip_worker(const char *kind, const char *id, int w, int h) {
  int px = MAX(w, h);
  if (w < 1 || h < 1 || px > 1280) return 1;
  alarm(5);
  pixman_image_t *im;
  if (!strcmp(kind, "pin")) im = icon_load_file(id, px);
  else {
    const char *a[] = {"cliphist", "decode", id, NULL};
    size_t n = 0;
    char *buf = run_out(a, &n);
    im = icon_from_memory((const uint8_t *)buf, n, px);
    free(buf);
  }
  im = image_shrink(trim(im), w, h); /* aqui y no al dibujar: reducirla en cada cuadro trababa el desplazamiento */
  if (!im) return 1;
  int dim[] = {pixman_image_get_width(im), pixman_image_get_height(im)};
  fwrite(dim, sizeof dim, 1, stdout);
  for (int i = 0; i < dim[1]; i++)
    fwrite((uint8_t *)pixman_image_get_data(im) + i * pixman_image_get_stride(im), 4, dim[0], stdout);
  pixman_image_unref(im);
  return 0;
}
static void thumb_done(const void *data, size_t size, void *token) {
  if ((uintptr_t)token != clip_epoch) return;
  int dim[2];
  if (size >= sizeof dim && thumb_index >= 0 && thumb_index < L.nclips) {
    memcpy(dim, data, sizeof dim);
    int w = dim[0], h = dim[1];
    if (w > 0 && h > 0 && w <= 1280 && h <= 1280 && size == sizeof dim + w * h * 4) {
      pixman_image_t *im = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h, NULL, 0);
      if (im) memcpy(pixman_image_get_data(im), (const char *)data + sizeof dim, w * h * 4);
      L.clips[thumb_index].thumb = im;
    }
  }
  thumb_index = -1;
  surf_dirty(&L.surf);
}
void clip_thumb(Clip *c, int w, int h) {
  if (thumb_index >= 0 || c->tried || !c->image) return;
  c->tried = true;
  thumb_index = c - L.clips;
  char id[32], width[16], height[16];
  snprintf(id, sizeof id, "%.*s", (int)strcspn(c->line, "\t"), c->line);
  snprintf(width, sizeof width, "%d", MIN(1280, w));
  snprintf(height, sizeof height, "%d", h);
  const char *v[] = {"/proc/self/exe", "--clip-thumbnail", c->pin ? "pin" : "history", c->pin ? c->line : id, width, height, NULL};
  capture_binary(v, thumb_done, (void *)clip_epoch);
}
/* copia y, ya copiado, pega en la ventana que vuelve a tener el foco, como Windows. En una terminal el texto se pega con
 * Ctrl+Mayus+V; una imagen no: ahi las apps que las aceptan (Claude Code) esperan Ctrl+V */
static int paste_fire(sd_event_source *src, uint64_t t, void *shift) { sd_event_source_unref(src); paste_keys(shift); return 0; }
static void clip_copied(int status, void *shift) { if (!status) timer_after(250, paste_fire, shift); } /* mientras vuelve el foco y llega la copia */
static bool is_terminal(const char *app) {
  static const char *const T[] = {"foot*", "*onsole", "*erminal*", "kitty", "Alacritty", "*term", "org.wezfurlong.wezterm", "*ghostty"};
  for (size_t i = 0; i < sizeof T / sizeof *T; i++) if (!fnmatch(T[i], app, 0)) return true;
  return false;
}
void clip_use(Clip *c) {
  const char *how = !c->pin ? "printf '%s' \"$1\" | cliphist decode | wl-copy" : c->image ? "wl-copy -t image/png < \"$1\"" : "wl-copy < \"$1\"";
  const char *v[] = {"sh", "-c", how, "sh", c->line, NULL};
  pid_t pid = spawn(v, -1);
  if (S.clip_paste) wait_child(pid, clip_copied, (void *)(intptr_t)(!c->image && is_terminal(last_app())));
}
/* cambios al historial: los hace otro programa y al terminar se vuelve a leer; mientras tanto no se acepta otro */
static void clip_changed(int status, void *token) { if ((uintptr_t)token == clip_epoch) clips_load(); }
static void clip_change(const char *cmd, const char *line, const char *file) {
  const char *v[] = {"/bin/sh", "-c", cmd, "sh", line, file, NULL};
  pid_t pid = spawn(v, -1);
  clip_loading = pid > 0;
  wait_child(pid, clip_changed, (void *)clip_epoch);
}
void clip_delete(Clip *c) {
  if (clip_loading) return;
  if (c->pin) { unlink(c->line); clips_load(); }
  else clip_change("printf '%s' \"$1\" | cliphist delete", c->line, NULL);
}
void clip_pin(Clip *c) {
  if (clip_loading) return;
  if (c->pin) { clip_delete(c); return; }
  L.sel = 0;
  char *pd = pins_dir(), name[64];
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  snprintf(name, sizeof name, "%lld%09ld%s", (long long)ts.tv_sec, ts.tv_nsec, c->image ? ".png" : ".txt");
  char *f = path_join(pd, name);
  clip_change("printf '%s' \"$1\" | cliphist decode > \"$2\"", c->line, f);
  free(f); free(pd);
}
void clip_clear_all(void) { /* los anclados se quedan */
  if (clip_loading) return;
  L.sel = 0;
  clip_change("cliphist wipe", NULL, NULL);
}
static void clip_menu_act(int id, void *u) {
  int r = (int)(intptr_t)u;
  if (!L.open || L.mode != L_CLIP || r < 0 || r >= L.nidx) return;
  Clip *k = &L.clips[L.idx[r]];
  if (id == 1) clip_delete(k);
  else if (id == 2) clip_pin(k);
  else if (id == 3) clip_clear_all();
}
void clip_menu(Surf *f, int r, int x, int y) { /* como Windows 10: Delete, Pin/Unpin, Clear all */
  MItem *it = calloc(4, sizeof *it);
  int n = 0;
  it[n++] = (MItem){strdup("Delete"), 1, true};
  it[n++] = (MItem){strdup(L.clips[L.idx[r]].pin ? "Unpin" : "Pin"), 2, true};
  it[n++] = (MItem){strdup("Clear all"), 3, true};
  menu_show_at(f, x, y, it, n, clip_menu_act, (void *)(intptr_t)r, NULL);
}
