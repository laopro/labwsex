/* notify/popups.c: avisos emergentes: medir, dibujar, apilar y clics */
#include "notify/notify.h"

static void stack_press(Surf *f, int x, int y, uint32_t button, uint32_t serial);
static void stack_leave(Surf *f);
static void stack_motion(Surf *f, int x, int y);

Surf popup_stack, osd;
static int hover_note = -1, hover_act = -1;

/* ---------- texto: quitar marcas HTML sencillas ---------- */
char *text_plain(const char *s) {
  char *r = malloc(strlen(s) + 1), *d = r;
  bool tags = true;
  while (*s) {
    if (tags && *s == '<') { const char *e = strchr(s, '>'); if (e) { s = e + 1; continue; } tags = false; }
    if (*s == '&') {
      static const char *const E[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&#39;", "'"}, {"&nbsp;", " "}};
      bool done = false;
      for (size_t i = 0; i < sizeof E / sizeof *E && !done; i++)
        if (!strncmp(s, E[i][0], strlen(E[i][0]))) { *d++ = E[i][1][0]; s += strlen(E[i][0]); done = true; }
      if (done) continue;
    }
    *d++ = *s++;
  }
  *d = 0;
  return r;
}

/* ---------- dibujo ---------- */
pixman_image_t *note_icon(Note *n, int px) {
  if (n->raw) {
    if (!n->img || n->img_px != px) {
      if (n->img) pixman_image_unref(n->img);
      /* image-data: RGB(A) por filas con "rowstride" */
      uint8_t *rgba = malloc((size_t)n->rw * n->rh * 4);
      if (!rgba) { n->img = NULL; return NULL; }
      for (int y = 0; y < n->rh; y++)
        for (int x = 0; x < n->rw; x++) {
          const uint8_t *s = n->raw + (size_t)y * n->rstride + (size_t)x * n->rch;
          uint8_t *d = rgba + ((size_t)y * n->rw + x) * 4;
          d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = n->ralpha ? s[3] : 255;
        }
      n->img = icon_from_argb(n->rw, n->rh, rgba, false, px);
      free(rgba);
      n->img_px = px;
    }
    return n->img;
  }
  if (!n->icon || !*n->icon) return NULL;
  if (n->icon[0] == '/' || !strncmp(n->icon, "file://", 7)) {
    if (!n->img || n->img_px != px) {
      if (n->img) pixman_image_unref(n->img);
      n->img = icon_load_file(n->icon + (n->icon[0] == '/' ? 0 : 7), px);
      n->img_px = px;
    }
    return n->img;
  }
  return icon_get(n->icon, px, NULL);
}
static int body_lines(Ctx *c, Note *n, int tw, char **lines) {
  return n->body && *n->body ? text_wrap(c, F_NORMAL, n->body, tw, lines, 3) : 0;
}
static const char *app_label(Note *n) {
  if (n->app && *n->app && strcmp(n->app, "notify-send")) return n->app;
  return "Notification";
}
static int note_height(Ctx *c, Note *n) {
  char *lines[4];
  bool ic = note_icon(n, ICON * c->s) != NULL;
  int tw = W_NOTE - 2 * PAD - (ic ? ICON + 12 : 0);
  int nl = body_lines(c, n, tw, lines);
  for (int i = 0; i < nl; i++) free(lines[i]);
  int lh = font_line(c, F_NORMAL);
  int body = lh + nl * lh + (n->value >= 0 ? 12 : 0);
  if (ic) body = MAX(body, ICON);
  int h = HEAD + body + PAD;
  int nact = 0;
  for (int i = 0; i < n->nactions; i++) nact += strcmp(n->actions[2 * i], "default") != 0;
  if (nact) h += BTN_H + 4;
  return h;
}
static void action_rect(Note *n, int k, int nact, int *x, int *w) {
  int aw = (W_NOTE - 2 * PAD - (nact - 1) * 4) / nact;
  *x = PAD + k * (aw + 4);
  *w = aw;
}
static void paint_note(Ctx *c, Note *n, int y, int w, int idx) {
  bool over = idx == hover_note;
  fill(c, 0, y, w, n->h, C_BORDER);
  fill(c, 1, y + 1, w - 2, n->h - 2, over && hover_act == -1 ? 0xff333333 : C_BG);
  int lh = font_line(c, F_NORMAL);
  text_draw(c, F_NORMAL, PAD - 4, y + 6, HEAD - 10, w - PAD - X_W, 0xffc0c0c0, app_label(n));
  if (over) { /* x de cerrar, solo al pasar el raton (como Windows) */
    int bx = w - X_W - 2, by = y + 4, bs = HEAD - 8;
    if (hover_act == ACT_X) fill(c, bx, by, X_W - 4, bs, C_HOVER);
    int cx = bx + (X_W - 4) / 2, cy = by + bs / 2;
    for (int k = -4; k <= 4; k++) { fill(c, cx + k, cy + k, 1, 1, C_FG); fill(c, cx + k, cy - k, 1, 1, C_FG); }
  }
  pixman_image_t *ic = note_icon(n, ICON * c->s);
  int tx = PAD, top = y + HEAD;
  if (ic) { icon_draw(c, ic, PAD, top, ICON); tx += ICON + 12; }
  int tw = w - tx - PAD, ty = top;
  text_draw(c, F_BOLD, tx, ty, lh, tw, C_WHITE, n->summary);
  ty += lh;
  char *lines[4];
  int nl = body_lines(c, n, tw, lines);
  for (int i = 0; i < nl; i++) {
    text_draw(c, F_NORMAL, tx, ty, lh, tw, 0xffa6a6a6, lines[i]);
    free(lines[i]);
    ty += lh;
  }
  if (n->value >= 0) {
    fill(c, tx, ty + 4, tw, 4, C_BORDER);
    fill(c, tx, ty + 4, tw * CLAMP(n->value, 0, 100) / 100, 4, C_ACCENT);
  }
  int nact = 0, k = 0;
  for (int i = 0; i < n->nactions; i++) nact += strcmp(n->actions[2 * i], "default") != 0;
  for (int i = 0; i < n->nactions && nact; i++) {
    if (!strcmp(n->actions[2 * i], "default")) continue;
    int ax, aw, ay = y + n->h - PAD - BTN_H;
    action_rect(n, k, nact, &ax, &aw);
    bool hot = over && hover_act == i;
    fill(c, ax, ay, aw, BTN_H, hot ? 0xff4a4a4a : C_BTN);
    int tw2 = text_width(c, F_NORMAL, n->actions[2 * i + 1]);
    text_draw(c, F_NORMAL, ax + MAX(6, (aw - tw2) / 2), ay, BTN_H, aw - 12, C_WHITE, n->actions[2 * i + 1]);
    k++;
  }
}
static void stack_paint(Surf *f, Ctx *c) {
  /* como Windows: el mas nuevo junto a la barra (abajo) y los anteriores suben */
  int y = S.notif_top ? 0 : f->h, i = 0;
  for (Note *n = notes; n && i < MAX_SHOWN; n = n->next) {
    if (n->osd) continue;
    if (!S.notif_top) y -= n->h;
    n->y = y;
    paint_note(c, n, y, f->w, i++);
    y += S.notif_top ? n->h + GAP : -GAP;
  }
}
void popups_relayout(void) {
  int h = 0, k = 0;
  bool has_osd = false;
  Ctx t = {NULL, popup_stack.scale ? popup_stack.scale : 1};
  for (Note *n = notes; n; n = n->next) {
    if (n->osd) { has_osd = true; continue; }
    if (k++ >= MAX_SHOWN) continue;
    n->h = note_height(&t, n);
    h += n->h + (h ? GAP : 0);
  }
  bool screen = !wl_list_empty(&G.outputs);
  if (h && !popup_stack.s && screen) {
    surf_init(&popup_stack);
    popup_stack.paint = stack_paint;
    popup_stack.press = stack_press;
    popup_stack.motion = stack_motion;
    popup_stack.leave = stack_leave;
    surf_layer(&popup_stack, NULL, ZWLR_LAYER_SHELL_V1_LAYER_TOP, (S.notif_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, W_NOTE, h,
               0, "notifications");
    zwlr_layer_surface_v1_set_margin(popup_stack.ls, 12, 12, 12, 0);
    wl_surface_commit(popup_stack.s);
  } else if (!h && popup_stack.s) surf_destroy(&popup_stack);
  else if (h && popup_stack.s) { surf_resize(&popup_stack, W_NOTE, h); surf_dirty(&popup_stack); }
  if (has_osd && !osd.s && screen) {
    surf_init(&osd);
    osd.paint = osd_paint;
    surf_layer(&osd, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, OSD_W, OSD_H, 0, "osd");
    zwlr_layer_surface_v1_set_margin(osd.ls, 50, 0, 0, 50); /* arriba a la izquierda, como Windows 10 */
    struct wl_region *none = wl_compositor_create_region(G.comp);
    wl_surface_set_input_region(osd.s, none); /* los clics la atraviesan */
    wl_region_destroy(none);
    wl_surface_commit(osd.s);
  } else if (!has_osd && osd.s) surf_destroy(&osd);
  else if (has_osd && osd.s) surf_dirty(&osd);
}

/* ---------- cerrar y acciones ---------- */
void note_close(Note *n, uint32_t reason) {
  for (Note **p = &notes; *p; p = &(*p)->next)
    if (*p == n) { *p = n->next; break; }
  sd_bus_emit_signal(G.user, "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "NotificationClosed", "uu", n->id, reason);
  note_free(n);
  hover_note = hover_act = -1;
  popups_relayout();
}
static int note_expired(sd_event_source *s, uint64_t t, void *u) {
  Note *n = u;
  sd_event_source_disable_unref(n->timer);
  n->timer = NULL;
  note_close(n, 1);
  return 0;
}
static Note *note_visible(int i) {
  int k = 0;
  for (Note *n = notes; n; n = n->next) if (!n->osd && k++ == i) return n;
  return NULL;
}
static void popup_hit(int x, int y, int *ni, int *ai) {
  *ni = *ai = -1;
  int k = 0;
  for (Note *n = notes; n && k < MAX_SHOWN; n = n->next) {
    if (n->osd) continue;
    if (y >= n->y && y < n->y + n->h) {
      *ni = k;
      if (y < n->y + HEAD && x >= W_NOTE - X_W - 2) { *ai = ACT_X; return; }
      int nact = 0, j = 0;
      for (int i = 0; i < n->nactions; i++) nact += strcmp(n->actions[2 * i], "default") != 0;
      for (int i = 0; i < n->nactions && nact; i++) {
        if (!strcmp(n->actions[2 * i], "default")) continue;
        int ax, aw;
        action_rect(n, j++, nact, &ax, &aw);
        int ay = n->y + n->h - PAD - BTN_H;
        if (x >= ax && x < ax + aw && y >= ay && y < ay + BTN_H) *ai = i;
      }
      return;
    }
    k++;
  }
}
static void stack_motion(Surf *f, int x, int y) {
  int ni, ai;
  popup_hit(x, y, &ni, &ai);
  if (ni != hover_note || ai != hover_act) { hover_note = ni; hover_act = ai; surf_dirty(f); }
}
static void stack_leave(Surf *f) { hover_note = hover_act = -1; surf_dirty(f); }
static void note_invoke(Note *n, const char *key) {
  sd_bus_emit_signal(G.user, "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "ActionInvoked", "us", n->id, key);
}
static void stack_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  int ni, ai;
  popup_hit(x, y, &ni, &ai);
  Note *n = note_visible(ni);
  if (!n) return;
  if (button == 0x110 && ai != ACT_X) {
    if (ai >= 0) note_invoke(n, n->actions[2 * ai]);
    else
      for (int i = 0; i < n->nactions; i++)
        if (!strcmp(n->actions[2 * i], "default")) note_invoke(n, "default");
  }
  note_close(n, 2);
}
uint32_t popup_show(Note *n, uint32_t replaces, int timeout, int urgency) {
  /* reemplazar: mismo id o misma etiqueta "sincrona" (osd) */
  Note *old = NULL;
  for (Note *o = notes; o && !old; o = o->next)
    if ((replaces && o->id == replaces) || (n->sync && o->sync && !strcmp(o->sync, n->sync))) old = o;
  n->id = old ? old->id : replaces ? replaces : next_id++;
  if (old) {
    for (Note **p = &notes; *p; p = &(*p)->next)
      if (*p == old) { *p = old->next; break; }
    note_free(old);
  }
  n->next = notes;
  notes = n;
  if (timeout < 0) timeout = n->osd ? 1500 : S.notif_timeout * 1000;
  if (timeout > 0) n->timer = timer_after(timeout, note_expired, n);
  popups_relayout();
  (void)urgency;
  return n->id;
}
/* labwc no avisa cuando desaparece la pantalla de un aviso: rehacerlos en una que exista */
void notify_settings_changed(void);
void notify_screens_changed(void) {
  if (osd.s) surf_destroy(&osd);
  notify_settings_changed();
}
