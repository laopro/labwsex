/* pane/notifications.c: Centro de actividades (avisos por app y cuadros de abajo) y No molestar */
#include "pane/pane.h"

/* para el menu del clic derecho del icono de avisos */
bool notif_dnd(void) {
  char *p = path_join(G.rt, "labwc-dnd");
  bool on = !access(p, F_OK);
  free(p);
  return on;
}
void notif_dnd_toggle(void) {
  char *p = path_join(G.rt, "labwc-dnd");
  if (!access(p, F_OK)) unlink(p);
  else save_text(p, "");
  free(p);
  bar_dirty_all();
}

/* ---------- Centro de actividades: medidas de Windows 10 ---------- */
enum { MAXN = 20, SIDE = 16, LINE = 20, IMG = 48, TILE_W = 88, TILE_GAP = 4 };
#define C_CARD 0xff282828
#define C_TILE 0xff4c4c4c
#define C_TILE_HOT 0xff636363
static const struct { const char *name, *icon; } TILES[] = {
    {"Night light", "night-light-symbolic"}, {"Project", "display-projector-symbolic"},
    {"Screen snip", "edit-cut-symbolic"}, {"All settings", "preferences-system-symbolic"}};

static const char *app_of(const NoteView *v) { return v->app && *v->app && strcmp(v->app, "notify-send") ? v->app : "Notification"; }
static const char *file_of(const NoteView *v) { /* la imagen que mando, o NULL */
  const char *p = v->icon ? v->icon : "";
  if (!strncmp(p, "file://", 7)) p += 7;
  return *p == '/' ? p : NULL;
}
static void group_icon(Row *r, const NoteView *v) {
  char low[64];
  size_t n = 0;
  for (const char *p = app_of(v); *p && n < sizeof low - 1; p++) low[n++] = *p == ' ' ? '-' : tolower((unsigned char)*p);
  low[n] = 0;
  const char *names[] = {v->entry, file_of(v) ? NULL : v->icon, low};
  for (int i = 0; i < 3; i++)
    if (names[i] && *names[i] && icon_get(names[i], 16, NULL)) { snprintf(r->icon, sizeof r->icon, "%s", names[i]); return; }
  snprintf(r->icon, sizeof r->icon, "preferences-system-notifications-symbolic");
}
void notif_rows(void) {
  NoteView v[MAXN];
  bool done[MAXN] = {0};
  int n = notify_history(v, MAXN);
  row_add(R_LINK, 1, "Manage notifications", NULL);
  for (int i = 0; i < n; i++) { /* juntos los de cada app; primero la del mas nuevo */
    if (done[i]) continue;
    group_icon(row_add(R_GROUP, 0, app_of(&v[i]), NULL), &v[i]);
    for (int j = i; j < n; j++)
      if (!done[j] && !strcmp(app_of(&v[i]), app_of(&v[j]))) { done[j] = true; row_add(R_CARD, 100, NULL, NULL)->val = (int)v[j].id; }
  }
  if (!n) row_add(R_TEXT, 0, "No new notifications", NULL);
  else row_add(R_LINK, 2, "Clear all notifications", NULL);
  row_add(R_TILES, 3, NULL, NULL);
}
void pane_notes_changed(void) { if (P.kind == PANE_NOTIF) { notify_seen(); pane_rebuild(); } }

/* ---------- avisos ---------- */
typedef struct { NoteView v; pixman_image_t *img; char *title[4], *body[8]; int nt, nb, x, w; bool more; } Card; /* more: lleva flecha */
static bool card_open(Ctx *c, Row *r, Card *k) {
  *k = (Card){0};
  if (!notify_find((uint32_t)r->val, &k->v)) return false; /* se busca cada vez: puede llegar otro, o borrarse, con el panel abierto */
  bool open = P.note == k->v.id;
  const char *file = file_of(&k->v);
  k->img = file ? icon_get(file, IMG * c->s, NULL) : NULL;
  k->x = SIDE + 16 + (k->img ? IMG + 16 : 0);
  k->w = PW - SIDE - 36 - k->x;
  k->nt = text_wrap(c, F_BIG_BOLD, k->v.summary ? k->v.summary : "", k->w, k->title, open ? 4 : 2);
  k->nb = text_wrap(c, F_BIG, k->v.body ? k->v.body : "", k->w, k->body, open ? 8 : 1);
  k->more = open || (k->nt && text_width(c, F_BIG_BOLD, k->title[k->nt - 1]) > k->w) || (k->nb && text_width(c, F_BIG, k->body[k->nb - 1]) > k->w);
  return true;
}
static void card_free(Card *k) {
  for (int i = 0; i < k->nt; i++) free(k->title[i]);
  for (int i = 0; i < k->nb; i++) free(k->body[i]);
}
int note_card_h(Row *r) {
  Ctx t = {NULL, P.bar ? MAX(1, P.bar->scale) : 1};
  Card k;
  if (!card_open(&t, r, &k)) return 0;
  card_free(&k);
  r->on = k.more;
  return MAX(62 + LINE * (k.nt + k.nb), k.img ? 102 : 0);
}
static void when_text(time_t when, char *s, size_t n) { /* hoy la hora, esta semana el dia, y si no la fecha */
  *s = 0;
  if (!when) return;
  time_t now = time(NULL);
  struct tm a, b;
  localtime_r(&when, &a); localtime_r(&now, &b);
  bool today = a.tm_yday == b.tm_yday && a.tm_year == b.tm_year;
  strftime(s, n, today ? (S.clock24 ? "%H:%M" : "%-I:%M %p") : now - when < 6 * 86400 ? "%A" : "%d/%m/%Y", &a);
}
void paint_group(Ctx *c, Row *r, int y, bool hot) { /* icono y nombre de la app, al centro */
  int tw = text_width(c, F_MID_BOLD, r->text), x = MAX(SIDE, (PW - tw - 26) / 2);
  if (hot) {
    fill(c, SIDE, y, PW - 2 * SIDE, r->h, 0xff353535);
    cross(c, PW - SIDE - 25, y + 18, 10, 1, P.hpart == 2 ? C_FG : C_DIM);
  }
  draw_icon(c, r->icon, x, y + 14, 16);
  text_draw(c, F_MID_BOLD, x + 26, y + 1, r->h, PW - SIDE - x - 26, C_FG, r->text);
}
void paint_card(Ctx *c, Row *r, int y, bool hot) {
  Card k;
  if (!card_open(c, r, &k)) return;
  fill(c, SIDE, y, PW - 2 * SIDE, r->h - 4, C_CARD);
  icon_draw(c, k.img, SIDE + 16, y + 24, IMG);
  int ty = y + 21;
  for (int i = 0; i < k.nt; i++, ty += LINE) text_draw(c, F_BIG_BOLD, k.x, ty, LINE, k.w, C_FG, k.title[i]);
  for (int i = 0; i < k.nb; i++, ty += LINE) text_draw(c, F_BIG, k.x, ty, LINE, k.w, C_DIM, k.body[i]);
  char when[32];
  when_text(k.v.when, when, sizeof when);
  text_draw(c, F_NORMAL, k.x, ty, 26, k.w, C_DIM, when);
  for (int i = 0; k.more && i < 7; i++) { /* flecha: hacia arriba, desplegado */
    int yy = y + 38 + (P.note == k.v.id ? 3 - i : i - 3);
    uint32_t col = hot && P.hpart == 1 ? C_FG : C_DIM;
    fill(c, PW - SIDE - 26 + i, yy, 1, 1, col);
    fill(c, PW - SIDE - 14 - i, yy, 1, 1, col);
  }
  if (hot) { /* al pasar el raton: borrar y ajustes */
    int gx = PW - SIDE - 26, gy = y + (k.more ? 53 : 33);
    cross(c, PW - SIDE - 25, y + 14, 10, 1, P.hpart == 2 ? C_FG : C_DIM);
    draw_icon(c, "preferences-system-symbolic", gx, gy, 12);
    if (P.hpart != 3) fill(c, gx, gy, 12, 12, 0x66000000 | (C_CARD & 0xffffff)); /* apagado hasta que se apunta */
  }
  card_free(&k);
}

/* ---------- cuadros ---------- */
void paint_tiles(Ctx *c, Row *r, int y, bool hot) {
  for (int i = 0; i < 4; i++) {
    int x = SIDE + i * (TILE_W + TILE_GAP);
    bool over = hot && P.hpart == i + 1, on = !i && S.night, off = !i && !G.gamma_name; /* sin gamma no hay luz nocturna */
    fill(c, x, y, TILE_W, r->h, on ? (over ? C_ACCENT_HI : C_ACCENT) : over && !off ? C_TILE_HOT : C_TILE);
    draw_icon(c, TILES[i].icon, x + 4, y + 8, 16);
    text_draw(c, F_NORMAL, x + 4, y + 42, 22, TILE_W - 8, off ? C_DIM : C_FG, TILES[i].name);
  }
}
int notif_part(Row *r, int x, int y) {
  if (r->k != R_TILES) {
    if (x < PW - SIDE - 36 || x >= PW - SIDE) return 0;
    if (r->k == R_GROUP || y < 28) return 2;
    return r->on && y < 48 ? 1 : y < (r->on ? 70 : 50) ? 3 : 0;
  }
  int i = (x - SIDE) / (TILE_W + TILE_GAP);
  return x >= SIDE && i < 4 && (x - SIDE) % (TILE_W + TILE_GAP) < TILE_W ? i + 1 : 0;
}
static void tile_act(int i) {
  Surf *bar = P.bar;
  if (i == 1) { if (G.gamma_name) { settings_set("display", "night_light", S.night ? "false" : "true"); pane_rebuild(); } }
  else if (i == 2) pane_toggle(PANE_PROJ, bar);
  else { pane_close(); if (i == 3) snip_start(); else open_settings("Home"); }
}
static void group_remove(Row *r) { /* los avisos que siguen a su encabezado */
  uint32_t ids[MAXN];
  int k = 0;
  for (Row *a = r + 1; a < P.r + P.n && a->k == R_CARD && k < MAXN; a++) ids[k++] = (uint32_t)a->val;
  notify_remove(ids, k);
}
void notif_act(Row *r, int part) {
  NoteView v;
  if (r->k == R_GROUP) { if (part == 2) { group_remove(r); pane_rebuild(); } }
  else if (r->k == R_CARD && part == 2) { notify_remove(&(uint32_t){(uint32_t)r->val}, 1); pane_rebuild(); }
  else if (r->id == 1 || (r->k == R_CARD && part == 3)) { pane_close(); open_settings("Notifications"); }
  else if (r->id == 2) { notify_clear(); pane_rebuild(); }
  else if (r->id == 3) tile_act(part);
  else if (part) { if (r->on) { P.note = P.note == (uint32_t)r->val ? 0 : (uint32_t)r->val; pane_rebuild(); } }
  else if (notify_find((uint32_t)r->val, &v) && (file_of(&v) || (v.entry && *v.entry))) { /* su archivo, o su app */
    const char *a[] = {file_of(&v) ? "xdg-open" : "gtk-launch", file_of(&v) ? file_of(&v) : v.entry, NULL};
    spawn(a, -1);
    pane_close();
  }
}
