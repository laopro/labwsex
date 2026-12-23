/* launcher/clips.c: historial del portapapeles (Win+V): leerlo, miniaturas, usar, borrar y fijar */
#include "launcher/launcher.h"

static char *clip_dir(const char *sub, bool cache) {
  char *base = cache ? xdg_dir("XDG_CACHE_HOME", ".cache") : xdg_dir("XDG_DATA_HOME", ".local/share");
  char *d = path_join(base, "labwc-clip"), *r = sub ? path_join(d, sub) : strdup(d);
  free(base); free(d);
  return r;
}
static uintptr_t clip_epoch;
bool thumb_busy, clip_loading;
void clips_free(void) {
  clip_epoch++;
  thumb_busy = clip_loading = false;
  for (int i = 0; i < L.nclips; i++) {
    free(L.clips[i].text); free(L.clips[i].line);
    if (L.clips[i].thumb) pixman_image_unref(L.clips[i].thumb);
  }
  free(L.clips);
  L.clips = NULL;
  L.nclips = 0;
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
static void clip_listed(const char *text, int status, void *token) {
  if ((uintptr_t)token != clip_epoch) return;
  clip_loading = false;
  char *out = strdup(text);
  char *sv;
  for (char *l = out ? strtok_r(out, "\n", &sv) : NULL; l; l = strtok_r(NULL, "\n", &sv)) {
    char *tab = strchr(l, '\t');
    if (!tab) continue;
    Clip *c = clip_add();
    c->line = strdup(l);
    const char *t = tab + 1;
    c->image = !strncmp(t, "[[ binary data ", 15);
    if (c->image) { /* "[[ binary data 120 KiB png 1920x1080 ]]" -> "Image 1920x1080" */
      char buf[96] = "Image", cp[256], *sv2;
      snprintf(cp, sizeof cp, "%s", t);
      for (char *k = strtok_r(cp, " ", &sv2); k; k = strtok_r(NULL, " ", &sv2)) {
        int a, b;
        char x;
        if (sscanf(k, "%d%c%d", &a, &x, &b) == 3 && x == 'x') snprintf(buf, sizeof buf, "Image %dx%d", a, b);
      }
      c->text = strdup(buf);
    } else c->text = strdup(t);
  }
  free(out);
  if (L.open && L.mode == L_CLIP) { launcher_refilter(); surf_dirty(&L.surf); }
}
void load_clips(void) {
  clips_free();
  /* anclados primero, el mas nuevo arriba */
  char *pd = clip_dir("pins", false);
  mkdir(pd, 0700);
  DIR *d = opendir(pd);
  struct dirent *e;
  PinFile *files = NULL;
  int nf = 0, cap = 0;
  while (d && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    struct stat st;
    if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) continue;
    if (nf == cap) {
      cap = cap ? cap * 2 : 16;
      PinFile *next = reallocarray(files, cap, sizeof *next);
      if (!next) break;
      files = next;
    }
    files[nf++] = (PinFile){path_join(pd, e->d_name), st.st_mtim};
  }
  if (d) closedir(d);
  if (nf > 1) qsort(files, nf, sizeof *files, cmp_mtime);
  for (int i = 0; i < nf; i++) {
    Clip *c = clip_add();
    c->pin = true;
    c->line = files[i].path;
    size_t n = strlen(c->line);
    c->image = n > 4 && !strcmp(c->line + n - 4, ".png");
    if (c->image) c->text = strdup("Pinned image");
    else {
      char t[220] = {0};
      int fd = open(c->line, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
      if (fd >= 0) { if (read(fd, t, sizeof t - 1) < 0) t[0] = 0; close(fd); }
      for (char *p = t; *p; p++) if (*p == '\n' || *p == '\t') *p = ' ';
      c->text = strdup(t);
    }
  }
  free(files);
  free(pd);
  clip_loading = true;
  const char *a[] = {"cliphist", "list", NULL};
  capture(a, clip_listed, (void *)clip_epoch);
}
static pixman_image_t *str_trim(pixman_image_t *im) { /* quitar el marco transparente (las miniaturas vienen en un cuadrado) */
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
int clip_worker(const char *kind, const char *id, int px) {
  if (px < 1 || px > 1280) return 1;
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
  im = str_trim(im);
  if (!im) return 1;
  int dim[] = {pixman_image_get_width(im), pixman_image_get_height(im)};
  fwrite(dim, sizeof dim, 1, stdout);
  for (int i = 0; i < dim[1]; i++)
    fwrite((uint8_t *)pixman_image_get_data(im) + i * pixman_image_get_stride(im), 4, dim[0], stdout);
  pixman_image_unref(im);
  return 0;
}
static int thumb_index;
static void thumb_done(const void *data, size_t size, void *token) {
  if ((uintptr_t)token != clip_epoch) return;
  thumb_busy = false;
  int dim[2];
  if (size >= sizeof dim && thumb_index < L.nclips) {
    memcpy(dim, data, sizeof dim);
    int w = dim[0], h = dim[1];
    if (w > 0 && h > 0 && w <= 1280 && h <= 1280 && size == sizeof dim + w * h * 4) {
      pixman_image_t *im = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h, NULL, 0);
      if (im) memcpy(pixman_image_get_data(im), (const char *)data + sizeof dim, w * h * 4);
      L.clips[thumb_index].thumb = im;
    }
  }
  surf_dirty(&L.surf);
}
void clip_thumb(Clip *c, int px) {
  if (thumb_busy || c->tried || !c->image) return;
  thumb_busy = c->tried = true;
  thumb_index = c - L.clips;
  char id[32], width[16];
  snprintf(id, sizeof id, "%.*s", (int)strcspn(c->line, "\t"), c->line);
  snprintf(width, sizeof width, "%d", MIN(1280, px));
  const char *v[] = {"/proc/self/exe", "--clip-thumbnail", c->pin ? "pin" : "history", c->pin ? c->line : id, width, NULL};
  capture_binary(v, thumb_done, (void *)clip_epoch);
}
/* copia y despues pega en la ventana que vuelve a tener el foco, como Windows.
 * Todo en un solo proceso: el atajo de pegar sale solo cuando la copia ya termino. */
#define PASTE "[ \"$3\" = 1 ] && command -v wtype >/dev/null || exit 0\n" \
              "sleep 0.25; app=$(cat \"$2\" 2>/dev/null)\n" \
              "case $app in foot|footclient|*onsole|*erminal*|kitty|Alacritty|*term|org.wezfurlong.wezterm) wtype -M ctrl -M shift -k v -m shift -m ctrl ;;\n" \
              "*) wtype -M ctrl -k v -m ctrl ;; esac"
void clip_use(Clip *c) {
  char *act = path_join(G.rt, "labwc-active");
  const char *how = !c->pin ? "printf '%s' \"$1\" | cliphist decode | wl-copy\n" PASTE
                    : c->image ? "wl-copy -t image/png < \"$1\"\n" PASTE : "wl-copy < \"$1\"\n" PASTE;
  const char *v[] = {"sh", "-c", how, "sh", c->line, act, S.clip_paste ? "1" : "0", NULL};
  spawn(v, -1);
  free(act);
}
/* cambios al historial: los hace otro programa y al terminar se vuelve a leer; mientras tanto no se acepta otro */
static void clip_changed(int status, void *token) { if ((uintptr_t)token == clip_epoch) reload_clips_keep(); }
static void clip_change(const char *cmd, const char *line, const char *file) {
  const char *v[] = {"/bin/sh", "-c", cmd, "sh", line, file, NULL};
  clip_loading = true;
  wait_child(spawn(v, -1), clip_changed, (void *)clip_epoch);
}
void clip_delete(Clip *c) {
  if (clip_loading) return;
  if (c->pin) { unlink(c->line); reload_clips_keep(); }
  else clip_change("printf '%s' \"$1\" | cliphist delete", c->line, NULL);
}
void clip_pin(Clip *c) {
  if (clip_loading) return;
  L.sel = 0;
  if (c->pin) { unlink(c->line); reload_clips_keep(); return; }
  char *pd = clip_dir("pins", false), *top = clip_dir(NULL, false), name[64];
  mkdir(top, 0700); mkdir(pd, 0700); /* la primera vez no existen */
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  snprintf(name, sizeof name, "%lld%09ld%s", (long long)ts.tv_sec, ts.tv_nsec, c->image ? ".png" : ".txt");
  char *f = path_join(pd, name);
  clip_change("printf '%s' \"$1\" | cliphist decode > \"$2\"", c->line, f);
  free(f); free(pd); free(top);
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
