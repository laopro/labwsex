/* desk/rename.c: cambiar nombre (F2): caja de texto y guardar */
#include "desk/desk.h"

static void box_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, C_BORDER);
  fill(c, 1, 1, f->w - 2, f->h - 2, C_WHITE);
  int a = MIN(rename_st.a, rename_st.b), b = MAX(rename_st.a, rename_st.b), lh = f->h - 2;
  char tmp[256];
  #define W(n) (snprintf(tmp, sizeof tmp, "%.*s", (int)(n), rename_st.s), text_width(c, F_NORMAL, tmp))
  int cx = W(rename_st.cur), off = MAX(0, cx - (f->w - 10)), x = 4 - off;
  int xa = x + W(a), xb = x + W(b);
  if (a != b) fill(c, xa, 2, xb - xa, lh - 2, C_ACCENT);
  snprintf(tmp, sizeof tmp, "%.*s", a, rename_st.s);
  text_draw(c, F_NORMAL, x, 1, lh, 0, 0xff000000, tmp);
  snprintf(tmp, sizeof tmp, "%.*s", b - a, rename_st.s + a);
  text_draw(c, F_NORMAL, xa, 1, lh, 0, a != b ? C_WHITE : 0xff000000, tmp);
  text_draw(c, F_NORMAL, xb, 1, lh, 0, 0xff000000, rename_st.s + b);
  if (a == b) fill(c, x + cx, 3, 1, lh - 4, 0xff000000);
  #undef W
}
static struct wl_buffer *clear_buf(void) { /* 1x1 transparente estirado: atrapa clics fuera sin gastar memoria */
  int fd = memfd_create("desk", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, 4) < 0) { if (fd >= 0) close(fd); return NULL; }
  struct wl_shm_pool *p = wl_shm_create_pool(G.shm, fd, 4);
  struct wl_buffer *b = wl_shm_pool_create_buffer(p, 0, 1, 1, 4, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(p);
  close(fd);
  return b;
}
static struct wl_buffer *clear;
static void catcher_conf(Surf *f) {
  if (!rename_st.vp || !(clear || (clear = clear_buf()))) return;
  wp_viewport_set_destination(rename_st.vp, f->w, f->h);
  wl_surface_attach(f->s, clear, 0, 0);
  wl_surface_damage_buffer(f->s, 0, 0, 1, 1);
  wl_surface_commit(f->s);
}
static void catcher_press(Surf *f, int x, int y, uint32_t b, uint32_t serial) { rename_commit(); }
void rename_start(Item *t) {
  if (!t || !t->file || !t->surf.s || rename_st.it) return;
  rename_st.it = t;
  snprintf(rename_st.s, sizeof rename_st.s, "%s", t->app ? t->label : t->file);
  char *dot = strrchr(rename_st.s, '.');
  rename_st.a = 0;
  rename_st.b = rename_st.cur = !t->dir && !t->app && dot && dot > rename_st.s ? (int)(dot - rename_st.s) : (int)strlen(rename_st.s);
  Ctx tc = {NULL, t->surf.scale};
  int w = 150, h = font_line(&tc, F_NORMAL) + 6;
  surf_init(&rename_st.box);
  rename_st.box.paint = box_paint;
  surf_layer(&rename_st.box, D.out, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, 0, "desktop-rename");
  zwlr_layer_surface_v1_set_margin(rename_st.box.ls, t->y + 5 + ICON + 2, 0, 0, MAX(0, t->x + CW / 2 - w / 2));
  zwlr_layer_surface_v1_set_keyboard_interactivity(rename_st.box.ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(rename_st.box.s);
  surf_init(&rename_st.catcher); /* un clic fuera termina, como en Windows */
  rename_st.catcher.on_configure = catcher_conf;
  rename_st.catcher.press = catcher_press;
  surf_layer(&rename_st.catcher, D.out, ZWLR_LAYER_SHELL_V1_LAYER_TOP, 15, 0, 0, -1, "desktop-rename");
  if (G.vp) rename_st.vp = wp_viewporter_get_viewport(G.vp, rename_st.catcher.s);
  kb_acquire();
  surf_dirty(&t->surf);
}
void rename_end(void) {
  Item *t = rename_st.it;
  rename_st.it = NULL;
  if (rename_st.vp) { wp_viewport_destroy(rename_st.vp); rename_st.vp = NULL; }
  if (rename_st.catcher.s) surf_destroy(&rename_st.catcher);
  if (rename_st.box.s) surf_destroy(&rename_st.box);
  if (t && t->surf.s) surf_dirty(&t->surf);
  kb_release();
}
/* acceso directo: se cambia el Name= de adentro (y se quitan las traducciones) */
static bool rename_entry(const char *path, const char *name) {
  char *s = read_file(path, NULL);
  struct stat st;
  if (!s || stat(path, &st) < 0) { free(s); return false; }
  char *tmp = malloc(strlen(path) + 8);
  sprintf(tmp, "%s.tmp~", path);
  FILE *f = fopen(tmp, "we");
  bool in = false, ok = f != NULL;
  for (char *p = s; f && *p;) {
    char *e = p + strcspn(p, "\n");
    int len = e - p;
    if (*p == '[') in = !strncmp(p, "[Desktop Entry]", 15);
    if (in && !strncmp(p, "Name=", 5)) fprintf(f, "Name=%s\n", name);
    else if (!(in && !strncmp(p, "Name[", 5))) fprintf(f, "%.*s\n", len, p);
    p = *e ? e + 1 : e;
  }
  if (f) { ok = !fclose(f) && ok; chmod(tmp, st.st_mode & 07777); }
  ok = ok && !rename(tmp, path);
  if (!ok) unlink(tmp);
  free(tmp); free(s);
  return ok;
}
void rename_commit(void) {
  Item *t = rename_st.it;
  if (!t) return;
  char nm[256];
  snprintf(nm, sizeof nm, "%s", rename_st.s);
  for (int n = strlen(nm); n && (nm[n - 1] == ' ' || nm[n - 1] == '.'); n--) nm[n - 1] = 0; /* como Windows */
  char *start = nm;
  while (*start == ' ') start++;
  if (*start && strcmp(start, t->app ? t->label : t->file)) {
    char *p = item_path(t);
    if (t->app) { if (!rename_entry(p, start)) notify_local("dialog-error", "Couldn't rename", t->label); }
    else if (strchr(start, '/')) notify_local("dialog-error", "Couldn't rename", "A name can't contain /");
    else {
      char *np = path_join(D.dir, start);
      if (!access(np, F_OK)) notify_local("dialog-error", "Couldn't rename", "There's already a file with that name");
      else if (renameat2(AT_FDCWD, p, AT_FDCWD, np, RENAME_NOREPLACE) < 0) notify_local("dialog-error", "Couldn't rename", t->label);
      else {
        UndoOp *u = undo_new(U_MOVE);
        undo_pair(u, p, np);
        undo_done(u);
        free(t->file); t->file = strdup(start); free(t->label); t->label = strdup(start); t->tmp = false; db_save(); /* conserva su lugar */
      }
      free(np);
    }
    free(p);
  }
  rename_end();
}
static int u8_prev(int i) { while (i > 0 && (rename_st.s[--i] & 0xc0) == 0x80); return i; }
static int u8_next(int i) { int n = strlen(rename_st.s); if (i < n) i++; while (i < n && (rename_st.s[i] & 0xc0) == 0x80) i++; return i; }
void rename_key(uint32_t sym, const char *u) {
  int n = strlen(rename_st.s);
  bool sel = rename_st.a != rename_st.b;
  if (sym == XKB_KEY_Escape) { rename_end(); return; }
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) { rename_commit(); return; }
  if (sym == XKB_KEY_BackSpace || sym == XKB_KEY_Delete) {
    if (!sel) { rename_st.a = rename_st.cur; rename_st.b = sym == XKB_KEY_BackSpace ? u8_prev(rename_st.cur) : u8_next(rename_st.cur); }
    cut_sel();
  } else if (sym == XKB_KEY_Left) rename_st.cur = sel ? MIN(rename_st.a, rename_st.b) : u8_prev(rename_st.cur), rename_st.a = rename_st.b = rename_st.cur;
  else if (sym == XKB_KEY_Right) rename_st.cur = sel ? MAX(rename_st.a, rename_st.b) : u8_next(rename_st.cur), rename_st.a = rename_st.b = rename_st.cur;
  else if (sym == XKB_KEY_Home) rename_st.cur = rename_st.a = rename_st.b = 0;
  else if (sym == XKB_KEY_End) rename_st.cur = rename_st.a = rename_st.b = n;
  else if (kb_ctrl() && (sym == XKB_KEY_a || sym == XKB_KEY_A)) { rename_st.a = 0; rename_st.b = rename_st.cur = n; }
  else if ((unsigned char)u[0] >= 0x20 && u[0] != 0x7f && !kb_ctrl()) {
    if (sel) cut_sel();
    size_t l = strlen(u);
    if (strlen(rename_st.s) + l >= sizeof rename_st.s) return;
    memmove(rename_st.s + rename_st.cur + l, rename_st.s + rename_st.cur, strlen(rename_st.s + rename_st.cur) + 1);
    memcpy(rename_st.s + rename_st.cur, u, l);
    rename_st.cur += l;
    rename_st.a = rename_st.b = rename_st.cur;
  } else return;
  surf_dirty(&rename_st.box);
}
