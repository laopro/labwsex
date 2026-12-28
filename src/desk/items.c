/* desk/items.c: cada icono: nombre, imagen, miniatura, dibujo, mostrarlo y quitarlo */
#include "desk/desk.h"

char *mime_globs, *mime_generic; /* /usr/share/mime: se leen al revisar la carpeta y se sueltan */
char *mime_of(const char *name) {
  char low[256];
  size_t n = 0;
  for (; name[n] && n < sizeof low - 1; n++) low[n] = name[n] >= 'A' && name[n] <= 'Z' ? name[n] + 32 : name[n];
  low[n] = 0;
  int bw = -1;
  size_t bl = 0;
  const char *bm = NULL, *bme = NULL;
  for (const char *p = mime_globs; p && *p;) {
    const char *e = p + strcspn(p, "\n"), *c1 = memchr(p, ':', e - p), *c2 = c1 ? memchr(c1 + 1, ':', e - c1 - 1) : NULL;
    if (*p != '#' && c2 && c2[1] == '*' && c2[2] == '.') {
      const char *pat = c2 + 2, *pe = memchr(pat, ':', e - pat);
      if (!pe) pe = e;
      size_t pl = pe - pat;
      int w = atoi(p);
      if (pl <= n && !memchr(pat, '*', pl) && !memchr(pat, '[', pl) && !memchr(pat, '?', pl) && !strncmp(low + n - pl, pat, pl) &&
          (w > bw || (w == bw && pl > bl))) { bw = w; bl = pl; bm = c1 + 1; bme = c2; }
    }
    p = *e ? e + 1 : e;
  }
  return bm ? strndup(bm, bme - bm) : NULL;
}
static void file_icon(Item *t, const char *path, struct stat *st) {
  char *m = mime_of(t->file);
  if (!m) { t->icon = strdup(st->st_mode & S_IXUSR ? "application-x-executable" : "text-x-generic"); return; }
  size_t ml = strlen(m);
  for (const char *p = mime_generic; p && *p;) { /* "mime:icono-generico" */
    const char *e = p + strcspn(p, "\n");
    if ((size_t)(e - p) > ml && p[ml] == ':' && !strncmp(p, m, ml)) { t->icon2 = strndup(p + ml + 1, e - p - ml - 1); break; }
    p = *e ? e + 1 : e;
  }
  t->thumb = !strncmp(m, "image/", 6) || !strncmp(m, "video/", 6) || !strcmp(m, "application/pdf");
  for (char *c = m; *c; c++) if (*c == '/') *c = '-';
  t->icon = m;
  if (!t->icon2) t->icon2 = strdup(!strncmp(m, "text-", 5) ? "text-x-generic" : "unknown");
}
/* acceso directo .desktop: nombre traducido, icono y orden. Solo se ejecuta si tiene permiso de ejecucion (como KDE) */
static bool desktop_entry(Item *t, const char *path, struct stat *st) {
  DEntry e;
  if (!dentry_read(path, &e)) return false;
  free(t->icon); free(t->exec); free(t->url);
  t->label = e.name; t->icon = e.icon; t->exec = e.exec; t->url = e.link ? e.url : NULL;
  if (!e.link) free(e.url);
  t->term = e.term;
  e.name = e.icon = e.exec = e.url = NULL;
  bool link = e.link;
  dentry_free(&e);
  t->app = (t->exec || t->url) && (st->st_mode & S_IXUSR);
  if (!t->icon) t->icon = strdup(link ? "text-html" : "application-x-executable");
  t->icon2 = strdup("application-x-executable");
  return t->label != NULL;
}
static void item_thumb_clear(Item *t) {
  if (t->thumbnail) pixman_image_unref(t->thumbnail);
  t->thumbnail = NULL;
  t->thumb_px = t->thumb_pending = 0;
}
bool item_fill(Item *t, bool force) { /* false: sigue igual y no hay que redibujarlo */
  char *p = t->file ? item_path(t) : NULL;
  struct stat st;
  if (p && stat(p, &st) < 0) memset(&st, 0, sizeof st);
  if (p && !force && t->label && t->thumb_dev == st.st_dev && t->thumb_ino == st.st_ino && t->thumb_ctime.tv_sec == st.st_ctim.tv_sec &&
      t->thumb_ctime.tv_nsec == st.st_ctim.tv_nsec) { free(p); return false; }
  free(t->label); free(t->icon); free(t->icon2); free(t->exec); free(t->url);
  t->label = t->icon = t->icon2 = t->exec = t->url = NULL;
  t->dir = t->app = t->term = t->thumb = false;
  if (!t->file) {
    t->label = strdup("Recycle Bin");
    t->icon = strdup(D.trash_full ? "user-trash-full" : "user-trash");
    t->icon2 = strdup("user-trash");
    return true;
  }
  size_t n = strlen(t->file);
  if (S_ISDIR(st.st_mode)) { t->dir = true; t->icon = strdup("folder"); }
  else if (S_ISREG(st.st_mode) && n > 8 && !strcmp(t->file + n - 8, ".desktop") && desktop_entry(t, p, &st)) {}
  else {
    free(t->icon); free(t->icon2); free(t->exec); free(t->url);
    t->icon = t->icon2 = t->exec = t->url = NULL;
    t->app = false;
    file_icon(t, p, &st);
  }
  if (!t->thumb || !S_ISREG(st.st_mode) || t->thumb_dev != st.st_dev || t->thumb_ino != st.st_ino ||
      t->thumb_ctime.tv_sec != st.st_ctim.tv_sec || t->thumb_ctime.tv_nsec != st.st_ctim.tv_nsec)
    item_thumb_clear(t);
  t->thumb = t->thumb && S_ISREG(st.st_mode);
  t->thumb_dev = st.st_dev;
  t->thumb_ino = st.st_ino;
  t->thumb_ctime = st.st_ctim;
  if (!t->label) t->label = strdup(t->file);
  free(p);
  return true;
}

/* ---------- dibujo ---------- */
/* Carga una miniatura por turno para poder atender Wayland entre archivos. */
static int thumb_fire(sd_event_source *s, uint64_t now, void *data) {
  sd_event_source_unref(s);
  D.thumb_timer = NULL;
  for (int i = 0; i < D.n; i++) {
    Item *t = D.it[i];
    if (!t->surf.s || !t->thumb_pending) continue;
    int px = t->thumb_pending;
    item_thumb_clear(t);
    t->thumb_px = px;
    char *path = item_path(t);
    t->thumbnail = thumb_create(path, px);
    free(path);
    if (t->thumbnail) surf_dirty(&t->surf);
    for (int j = i + 1; j < D.n; j++) {
      if (D.it[j]->surf.s && D.it[j]->thumb_pending) {
        D.thumb_timer = timer_after(16, thumb_fire, NULL);
        break;
      }
    }
    break;
  }
  return 0;
}
pixman_image_t *item_img(Item *t, int px) {
  pixman_image_t *img = NULL;
  if (t->thumb && t->thumb_px == px) img = t->thumbnail;
  else if (t->thumb && t->surf.s && px == ICON * t->surf.scale) {
    t->thumb_pending = px;
    if (!D.thumb_timer) D.thumb_timer = timer_after(16, thumb_fire, NULL);
  }
  if (!img) img = icon_get(t->icon, px, NULL);
  if (!img && t->icon2) img = icon_get(t->icon2, px, NULL);
  return img;
}
static void item_paint(Surf *f, Ctx *c) {
  Item *t = (Item *)f;
  char *ln[2] = {0};
  int n = text_wrap(c, F_NORMAL, t->label, CW - 6, ln, 2), lh = font_line(c, F_NORMAL);
  if ((t->sel || t->hover) && t != rename_st.it) { /* Windows 10: azul translucido seleccionado, blanco tenue al pasar */
    uint32_t bg = t->sel ? 0x66000000 | (S.accent & 0xffffff) : 0x26ffffff, bd = t->sel ? 0xb4000000 | (S.accent_hi & 0xffffff) : 0x40ffffff;
    int h = MIN(CH - 2, 5 + ICON + 4 + n * lh + 3);
    fill(c, 1, 1, CW - 2, h, bg);
    frame(c, 1, 1, CW - 2, h, bd);
  }
  pixman_image_t *img = item_img(t, ICON * c->s);
  if (!img) img = icon_get(t->dir ? "folder" : "text-x-generic", ICON * c->s, NULL);
  if (img) icon_draw(c, img, (CW - ICON) / 2, 5, ICON);
  int y = 5 + ICON + 3;
  for (int i = 0; i < n; i++) {
    int w = MIN(text_width(c, F_NORMAL, ln[i]), CW - 6), x = (CW - w) / 2;
    text_draw(c, F_NORMAL, x + 1, y + 1, lh, CW - 6, 0xb4000000, ln[i]); /* sombra, como Windows */
    text_draw(c, F_NORMAL, x, y, lh, CW - 6, C_FG, ln[i]);
    y += lh;
    free(ln[i]);
  }
}
void item_hide(Item *t) {
  item_thumb_clear(t);
  if (t == rename_st.it) rename_end(); /* lo borraron mientras se renombraba */
  if (t == D.drag) D.drag = NULL;
  if (t == D.last) D.last = NULL;
  if (t->surf.s) surf_destroy(&t->surf);
}
static void item_closed(Surf *f) { surf_destroy(f); }
void item_place(Item *t, int x, int y) {
  if (x == t->x && y == t->y) return;
  t->x = x; t->y = y;
  zwlr_layer_surface_v1_set_margin(t->surf.ls, y, 0, 0, x);
  wl_surface_commit(t->surf.s);
}
void item_show(Item *t) {
  if (!t->surf.s) {
    surf_init(&t->surf);
    t->surf.paint = item_paint;
    t->surf.press = item_press;
    t->surf.release = item_release;
    t->surf.motion = item_motion;
    t->surf.leave = item_leave;
    t->surf.closed = item_closed;
    surf_layer(&t->surf, D.out, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, CW, CH, 0, "desktop");
    if (zwlr_layer_shell_v1_get_version(G.layer) >= 4) /* Supr, F2, Enter tras un clic */
      zwlr_layer_surface_v1_set_keyboard_interactivity(t->surf.ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
    t->x = t->y = -1;
  }
  item_place(t, GX + t->col * CW, GY + t->row * CH);
}
void item_free(Item *t) {
  if (D.kitem == t && D.kfocus) { /* se borro el icono con el teclado (Supr): labwc activaria otra ventana */
    D.kitem = NULL;
    if (!D.refocus_t) D.refocus_t = timer_after(60, refocus_fire, NULL);
  }
  item_hide(t);
  free(t->file); free(t->label); free(t->icon); free(t->icon2); free(t->exec); free(t->url);
  free(t);
}
