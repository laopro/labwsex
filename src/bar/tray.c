/* bar/tray.c: bandeja del sistema (StatusNotifierItem), sus menus y la cajita ^ */
/* Bandeja del sistema (StatusNotifierItem): somos el "watcher" y el "host" a la vez.
 * Los menus de las apps (com.canonical.dbusmenu) se muestran con el mismo menu de la barra. */
#include "bar/bar.h"

#define SNI "org.kde.StatusNotifierItem"
#define WATCHER "org.kde.StatusNotifierWatcher"

typedef struct Item {
  struct Item *next;
  char *bus, *path, *key, *id; /* id: el "Id" de la app (steam, discord...), para recordar si va en la barra o en la cajita */
  char *icon, *att_icon, *theme_path, *menu, *status, *title, *tip;
  bool is_menu;
  uint8_t *pix;
  int pw, ph;
  pixman_image_t *img; /* icono desde los pixeles que manda la app */
  int img_px;
  sd_bus_slot *get, *sig, *act;
} Item;
static Item *items;

static void item_free(Item *it) {
  sd_bus_slot_unref(it->get);
  sd_bus_slot_unref(it->sig);
  sd_bus_slot_unref(it->act);
  free(it->bus); free(it->path); free(it->key); free(it->id); free(it->icon); free(it->att_icon);
  free(it->theme_path); free(it->menu); free(it->status); free(it->title); free(it->tip); free(it->pix);
  if (it->img) pixman_image_unref(it->img);
  free(it);
}
static bool has_icon(Item *it) { return (it->icon && *it->icon) || (it->att_icon && *it->att_icon) || it->pix; }
/* ---------- en la barra o en la cajita: por defecto todos van en la barra; ~/.config/labwc/tray-hidden lista los que tu mandaste a la cajita ---------- */
static char *hid_txt;
static bool hid_read;
static const char *item_id(Item *it) { return it->id && *it->id ? it->id : it->icon && *it->icon ? it->icon : it->key; }
static bool on_bar(Item *it) {
  if (S.tray_all) return true;
  if (!hid_read) { hid_txt = read_in(G.cfg, "tray-hidden"); hid_read = true; }
  const char *id = item_id(it);
  size_t l = strlen(id);
  for (const char *p = hid_txt; p && *p;) {
    const char *e = p + strcspn(p, "\n");
    if ((size_t)(e - p) == l && !strncmp(p, id, l)) return false;
    p = *e ? e + 1 : e;
  }
  return true;
}
static void set_on_bar(Item *it, bool on) {
  if (on_bar(it) == on) return;
  const char *id = item_id(it);
  size_t l = strlen(id);
  char *n = malloc((hid_txt ? strlen(hid_txt) : 0) + l + 2), *d = n;
  for (const char *p = hid_txt; p && *p;) { /* copiar sin el, y al final agregarlo si va a la cajita */
    const char *e = p + strcspn(p, "\n");
    if (!((size_t)(e - p) == l && !strncmp(p, id, l)) && e > p) { memcpy(d, p, e - p); d += e - p; *d++ = '\n'; }
    p = *e ? e + 1 : e;
  }
  if (!on) { memcpy(d, id, l); d += l; *d++ = '\n'; }
  *d = 0;
  free(hid_txt);
  hid_txt = n;
  save_cfg("tray-hidden", n);
  bar_dirty_all();
}
static Item *nth(int idx, bool bar) { /* el idx-esimo de la barra (bar) o de la cajita */
  int i = 0;
  for (Item *it = items; it; it = it->next)
    if (has_icon(it) && on_bar(it) == bar && i++ == idx) return it;
  return NULL;
}
static Item *visible(int idx) { return nth(idx, true); }
static int count(bool bar) {
  int n = 0;
  for (Item *it = items; it; it = it->next) n += has_icon(it) && on_bar(it) == bar;
  return n;
}
int tray_count(void) { return count(true); }
/* los iconos de sistema que no estan en la barra van en la cajita, al final (como Windows 10) */
static int vkind(int i) { int j = i - count(false); return j >= 0 ? bar_hidden_kind(j) : 0; }
int tray_hidden(void) { return count(false) + bar_hidden_n(); }
int tray_width(void) {
  int n = tray_count();
  return n ? 24 * n + 8 : 0;
}
static pixman_image_t *item_img(Item *it, int px) {
  bool att = it->status && !strcmp(it->status, "NeedsAttention") && it->att_icon && *it->att_icon;
  pixman_image_t *img = icon_get(att ? it->att_icon : it->icon, px, it->theme_path);
  if (!img && it->pix) {
    if (!it->img || it->img_px != px) {
      if (it->img) pixman_image_unref(it->img);
      it->img = icon_from_argb(it->pw, it->ph, it->pix, px);
      it->img_px = px;
    }
    img = it->img;
  }
  return img ? img : app_icon_get(NULL, px);
}
static int drag_slot = -1;
void tray_drag_slot(int idx) { if (idx != drag_slot) { drag_slot = idx; bar_dirty_all(); } }
pixman_image_t *tray_img(int idx, int px) { Item *it = visible(idx); return it ? item_img(it, px) : NULL; }
void tray_paint(Ctx *c, int x, int h) {
  int i = 0;
  for (Item *it = items; it; it = it->next) {
    if (!has_icon(it) || !on_bar(it)) continue;
    if (i == drag_slot) { i++; continue; } /* se esta arrastrando: queda el hueco */
    icon_draw(c, item_img(it, 16 * c->s), x + 8 + i * 24, (h - 16) / 2, 16);
    i++;
  }
}

const char *tray_tip(int idx) { /* el globo que pide la app; si no, su nombre */
  Item *it = visible(idx);
  return !it ? NULL : it->tip && *it->tip ? it->tip : it->title && *it->title ? it->title : it->id;
}

/* ---------- propiedades del elemento ---------- */
static void read_tip(Item *it, sd_bus_message *m) { /* (icono, imagenes, titulo, descripcion) */
  const char *icon, *title, *text;
  if (sd_bus_message_enter_container(m, 'v', "(sa(iiay)ss)") <= 0) return;
  sd_bus_message_enter_container(m, 'r', "sa(iiay)ss");
  free(it->tip);
  it->tip = NULL;
  if (sd_bus_message_read(m, "s", &icon) > 0 && sd_bus_message_skip(m, "a(iiay)") > 0 && sd_bus_message_read(m, "ss", &title, &text) > 0) it->tip = strdup(title);
  sd_bus_message_exit_container(m);
  sd_bus_message_exit_container(m);
}
static void read_pixmap(Item *it, sd_bus_message *m) {
  if (sd_bus_message_enter_container(m, 'v', "a(iiay)") <= 0) return;
  sd_bus_message_enter_container(m, 'a', "(iiay)");
  int best = 0;
  while (sd_bus_message_enter_container(m, 'r', "iiay") > 0) {
    int32_t w, h;
    const void *p;
    size_t n;
    if (sd_bus_message_read(m, "ii", &w, &h) > 0 &&
        sd_bus_message_read_array(m, 'y', &p, &n) > 0 &&
        w > 0 && h > 0 && w <= 1024 && h <= 1024 && n == (size_t)w * h * 4) {
      /* el mas cercano a 32 px, preferiendo los grandes */
      bool better = !best || (w >= 32 && (best < 32 || w < best)) || (best < 32 && w > best);
      if (better) {
        void *pixels = realloc(it->pix, n);
        if (pixels) {
          it->pix = pixels;
          memcpy(it->pix, p, n);
          it->pw = w; it->ph = h; best = w;
        }
      }
    }
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
  sd_bus_message_exit_container(m);
  if (it->img) { pixman_image_unref(it->img); it->img = NULL; }
}
static int got_props(sd_bus_message *m, void *u, sd_bus_error *e) {
  Item *it = u;
  it->get = sd_bus_slot_unref(it->get);
  if (sd_bus_message_is_method_error(m, NULL)) return 0;
  free(it->pix); it->pix = NULL;
  for (const char *k = NULL; bus_next(m, "sv", &k);) {
    char **s = !strcmp(k, "IconName") ? &it->icon : !strcmp(k, "Id") ? &it->id : !strcmp(k, "AttentionIconName") ? &it->att_icon
               : !strcmp(k, "IconThemePath") ? &it->theme_path : !strcmp(k, "Menu") ? &it->menu : !strcmp(k, "Status") ? &it->status
               : !strcmp(k, "Title") ? &it->title : NULL;
    if (s) { free(*s); *s = bus_str(m); }
    else if (!strcmp(k, "ItemIsMenu")) it->is_menu = bus_int(m, "b", it->is_menu);
    else if (!strcmp(k, "IconPixmap")) read_pixmap(it, m);
    else if (!strcmp(k, "ToolTip")) read_tip(it, m);
  }
  bar_dirty_all();
  return 0;
}
static void fetch(Item *it) {
  it->get = sd_bus_slot_unref(it->get);
  sd_bus_call_method_async(G.user, &it->get, it->bus, it->path, "org.freedesktop.DBus.Properties", "GetAll", got_props, it, "s", SNI);
}
static int item_signal(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *mem = sd_bus_message_get_member(m);
  if (mem && (!strncmp(mem, "New", 3) || !strcmp(mem, "PropertiesChanged"))) fetch(u);
  return 0;
}

/* ---------- watcher ---------- */
/* sin esta respuesta, si D-Bus rechaza la regla sd-bus cierra TODA la conexion (avisos, bandeja...) */
static int match_ok(sd_bus_message *m, void *u, sd_bus_error *e) { return 0; }
static void add_item(const char *bus, const char *path) {
  char *key;
  if (asprintf(&key, "%s%s", bus, path) < 0) return;
  for (Item *it = items; it; it = it->next)
    if (!strcmp(it->key, key)) { free(key); fetch(it); return; }
  Item *it = calloc(1, sizeof *it);
  it->bus = strdup(bus); it->path = strdup(path); it->key = key;
  Item **tail = &items;
  while (*tail) tail = &(*tail)->next;
  *tail = it;
  sd_bus_match_signal_async(G.user, &it->sig, bus, path, NULL, NULL, item_signal, match_ok, it);
  fetch(it);
  sd_bus_emit_signal(G.user, "/StatusNotifierWatcher", WATCHER, "StatusNotifierItemRegistered", "s", key);
}
static int m_reg_item(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *svc, *sender = sd_bus_message_get_sender(m);
  if (sd_bus_message_read(m, "s", &svc) < 0) return -EINVAL;
  if (svc[0] == '/') add_item(sender, svc);
  else add_item(svc, "/StatusNotifierItem");
  return sd_bus_reply_method_return(m, "");
}
static int m_reg_host(sd_bus_message *m, void *u, sd_bus_error *e) {
  sd_bus_emit_signal(G.user, "/StatusNotifierWatcher", WATCHER, "StatusNotifierHostRegistered", "");
  return sd_bus_reply_method_return(m, "");
}
static int p_items(sd_bus *b, const char *path, const char *iface, const char *prop, sd_bus_message *r, void *u, sd_bus_error *e) {
  sd_bus_message_open_container(r, 'a', "s");
  for (Item *it = items; it; it = it->next) sd_bus_message_append(r, "s", it->key);
  return sd_bus_message_close_container(r);
}
static int p_true(sd_bus *b, const char *path, const char *iface, const char *prop, sd_bus_message *r, void *u, sd_bus_error *e) {
  return sd_bus_message_append(r, "b", 1);
}
static int p_ver(sd_bus *b, const char *path, const char *iface, const char *prop, sd_bus_message *r, void *u, sd_bus_error *e) {
  return sd_bus_message_append(r, "i", 0);
}
static const sd_bus_vtable WATCH_VT[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("RegisterStatusNotifierItem", "s", "", m_reg_item, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RegisterStatusNotifierHost", "s", "", m_reg_host, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("RegisteredStatusNotifierItems", "as", p_items, 0, 0),
    SD_BUS_PROPERTY("IsStatusNotifierHostRegistered", "b", p_true, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("ProtocolVersion", "i", p_ver, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_SIGNAL("StatusNotifierItemRegistered", "s", 0),
    SD_BUS_SIGNAL("StatusNotifierItemUnregistered", "s", 0),
    SD_BUS_SIGNAL("StatusNotifierHostRegistered", "", 0),
    SD_BUS_VTABLE_END};

static int name_changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *name, *old, *now;
  if (sd_bus_message_read(m, "sss", &name, &old, &now) < 0 || *now) return 0;
  for (Item **p = &items; *p;) {
    Item *it = *p;
    if (!strcmp(it->bus, name)) {
      *p = it->next;
      sd_bus_emit_signal(G.user, "/StatusNotifierWatcher", WATCHER, "StatusNotifierItemUnregistered", "s", it->key);
      item_free(it);
      bar_dirty_all();
    } else p = &it->next;
  }
  return 0;
}

/* ---------- clics y menus ---------- */
typedef struct { char *bus, *menu; } MenuRef;
static struct { Surf *bar; int x; sd_bus_slot *call; MenuRef *ref; } pend; /* ref: de quien es el menu pedido */
static void ref_free(void *p) {
  MenuRef *r = p;
  free(r->bus); free(r->menu); free(r);
}
static void menu_clicked(int id, void *data) {
  MenuRef *r = data;
  sd_bus_call_method_async(G.user, NULL, r->bus, r->menu, "com.canonical.dbusmenu", "Event", NULL, NULL, "isvu", id, "clicked", "i", 0,
                           (uint32_t)time(NULL));
}
typedef struct { MItem *v; int n, cap; } Vec;
static char *clean_label(const char *s) { /* "_Abrir" -> "Abrir", "__" -> "_" */
  char *r = malloc(strlen(s) + 1), *d = r;
  for (; *s; s++) {
    if (*s == '_') { if (s[1] == '_') *d++ = *++s; continue; }
    *d++ = *s;
  }
  *d = 0;
  return r;
}
static void parse_node(sd_bus_message *m, int depth, Vec *v) {
  if (sd_bus_message_enter_container(m, 'r', "ia{sv}av") <= 0) return;
  int32_t id;
  sd_bus_message_read(m, "i", &id);
  char *label = NULL, *type = NULL, *toggle = NULL, *kids = NULL;
  int enabled = 1, vis = 1, state = -1;
  for (const char *k = NULL; bus_next(m, "sv", &k);) {
    char **s = !strcmp(k, "label") ? &label : !strcmp(k, "type") ? &type : !strcmp(k, "toggle-type") ? &toggle : !strcmp(k, "children-display") ? &kids : NULL;
    if (s) { free(*s); *s = bus_str(m); }
    else if (!strcmp(k, "enabled")) enabled = bus_int(m, "b", 1);
    else if (!strcmp(k, "visible")) vis = bus_int(m, "b", 1);
    else if (!strcmp(k, "toggle-state")) state = bus_int(m, "i", -1);
  }
  if (depth > 0 && vis && v->n < 200) {
    if (v->n == v->cap) v->v = realloc(v->v, sizeof(MItem) * (v->cap = v->cap ? v->cap * 2 : 16));
    bool sep = type && !strcmp(type, "separator");
    v->v[v->n++] = (MItem){sep ? strdup("") : clean_label(label ? label : ""), id, enabled && !sep, sep, toggle && *toggle, state == 1,
                           .indent = depth - 1, .submenu = kids && !strcmp(kids, "submenu")};
  }
  free(label); free(type); free(toggle); free(kids);
  sd_bus_message_enter_container(m, 'a', "v");
  while (sd_bus_message_enter_container(m, 'v', "(ia{sv}av)") > 0) {
    if (vis) parse_node(m, depth + 1, v);
    else sd_bus_message_skip(m, "(ia{sv}av)");
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
  sd_bus_message_exit_container(m);
}
static int got_layout(sd_bus_message *m, void *u, sd_bus_error *e) {
  MenuRef *r = u;
  pend.call = sd_bus_slot_unref(pend.call);
  if (sd_bus_message_is_method_error(m, NULL) || !surf_alive(pend.bar)) { ref_free(r); return 0; } /* quitaron esa pantalla mientras contestaba */
  uint32_t rev;
  Vec v = {0};
  sd_bus_message_read(m, "u", &rev);
  parse_node(m, 0, &v);
  /* sin separadores al principio, al final ni repetidos */
  int n = 0;
  for (int i = 0; i < v.n; i++) {
    if (v.v[i].sep && (n == 0 || v.v[n - 1].sep || v.v[n - 1].indent < v.v[i].indent)) { free(v.v[i].label); continue; }
    v.v[n++] = v.v[i];
  }
  while (n && v.v[n - 1].sep) free(v.v[--n].label);
  menu_show(pend.bar, pend.x, 26, v.v, n, menu_clicked, r, ref_free);
  return 0;
}
static void open_menu(Item *it) {
  if (!it->menu || !*it->menu) {
    sd_bus_call_method_async(G.user, NULL, it->bus, it->path, SNI, "ContextMenu", NULL, NULL, "ii", 0, 0);
    return;
  }
  MenuRef *r = calloc(1, sizeof *r);
  r->bus = strdup(it->bus); r->menu = strdup(it->menu);
  sd_bus_call_method_async(G.user, NULL, it->bus, it->menu, "com.canonical.dbusmenu", "AboutToShow", NULL, NULL, "i", 0);
  if (pend.call) { pend.call = sd_bus_slot_unref(pend.call); ref_free(pend.ref); }
  pend.ref = r;
  sd_bus_message *call = NULL;
  if (sd_bus_message_new_method_call(G.user, &call, it->bus, it->menu, "com.canonical.dbusmenu", "GetLayout") >= 0) {
    sd_bus_message_append(call, "ii", 0, -1);
    sd_bus_message_append(call, "as", 0);
    if (sd_bus_call_async(G.user, &pend.call, call, got_layout, r, 0) < 0) ref_free(r);
    sd_bus_message_unref(call);
  } else ref_free(r);
}
static int activated(sd_bus_message *m, void *u, sd_bus_error *e) {
  Item *it = u;
  it->act = sd_bus_slot_unref(it->act);
  if (sd_bus_message_is_method_error(m, NULL)) open_menu(it); /* la app no sabe "activarse": mostrar su menu */
  return 0;
}
static void item_click(Item *it, Surf *bar, int x, uint32_t button) {
  pend.bar = bar; pend.x = x;
  if (button == BTN_RIGHT || (button == BTN_LEFT && it->is_menu)) open_menu(it);
  else if (button == BTN_LEFT) {
    it->act = sd_bus_slot_unref(it->act);
    sd_bus_call_method_async(G.user, &it->act, it->bus, it->path, SNI, "Activate", activated, it, "ii", 0, 0);
  } else if (button == BTN_MIDDLE) sd_bus_call_method_async(G.user, NULL, it->bus, it->path, SNI, "SecondaryActivate", NULL, NULL, "ii", 0, 0);
}
void tray_press(Surf *bar, int x, int idx, uint32_t button) {
  Item *it = visible(idx);
  if (it) item_click(it, bar, x, button);
}
void tray_hide(int idx) {
  Item *it = visible(idx);
  if (it && !S.tray_all) set_on_bar(it, false);
}

/* ---------- la cajita (flechita ^ de Windows 10): rejilla de iconos encima de la barra ---------- */
#define CELL 40
static struct { Surf surf, *bar; int ax, aw, hover, down, x0, y0; bool open, moved; } F = {.hover = -1, .down = -1};
bool tray_box_open(void) { return F.open; }
static int box_cols(int n) { int c = 1; while (c * c < n) c++; return MIN(c, 5); }
void tray_box_close(void) {
  if (!F.open) return;
  F.open = false;
  surf_destroy(&F.surf);
  kb_release();
  bar_dirty_all();
}
static int box_at(int x, int y) {
  int n = tray_hidden(), cols = box_cols(n);
  if (x < 0 || y < 0) return -1;
  int i = y / CELL * cols + x / CELL;
  return x / CELL < cols && i < n ? i : -1;
}
static void box_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, C_MENU);
  int n = tray_hidden(), cols = box_cols(n), px = 16 * c->s;
  for (int i = 0; i < n; i++) {
    Item *it = nth(i, false);
    int x = i % cols * CELL, y = i / cols * CELL;
    if (i == F.hover) fill(c, x, y, CELL, CELL, C_MENU_HOT);
    if (F.moved && i == F.down) continue; /* se esta arrastrando */
    pixman_image_t *img = it ? item_img(it, px) : vkind(i) ? bar_stat_img(vkind(i), px) : NULL;
    if (img) icon_draw(c, img, x + (CELL - 16) / 2, y + (CELL - 16) / 2, 16);
  }
}
static void box_size(int *w, int *h) {
  int n = MAX(tray_hidden(), 1), cols = box_cols(n), rows = (n + cols - 1) / cols;
  *w = cols * CELL; *h = rows * CELL;
}
static void box_cell_dirty(int i) {
  int cols = box_cols(tray_hidden());
  if (i >= 0) surf_dirty_rect(&F.surf, i % cols * CELL, i / cols * CELL, CELL, CELL);
}
static void box_motion(Surf *f, int x, int y) {
  if (F.down >= 0 && !F.moved && (abs(x - F.x0) > 6 || abs(y - F.y0) > 6)) {
    F.moved = true;
    Item *it = nth(F.down, false);
    int k = vkind(F.down);
    drag_icon(f, it ? item_img(it, 16 * f->scale) : k ? bar_stat_img(k, 16 * f->scale) : NULL);
    surf_dirty(f);
  }
  int i = F.down >= 0 ? F.down : box_at(x, y);
  if (i != F.hover) { box_cell_dirty(F.hover); box_cell_dirty(i); F.hover = i; }
}
static void box_leave(Surf *f) {
  /* arrastrar un icono fuera de la cajita (hacia la barra) lo deja en la barra; labwc no avisa al soltar fuera de ella */
  if (F.down >= 0) { drag_icon(NULL, NULL); tray_box_drop(); return; }
  box_cell_dirty(F.hover);
  F.hover = -1;
}
static void box_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  F.down = box_at(x, y); F.x0 = x; F.y0 = y; F.moved = false;
}
static void box_release(Surf *f, int x, int y, uint32_t button) {
  int i = F.down;
  bool moved = F.moved;
  F.down = -1;
  if (moved) { drag_icon(NULL, NULL); surf_dirty(f); }
  Item *it = i >= 0 ? nth(i, false) : NULL;
  int vk = i >= 0 ? vkind(i) : 0;
  if (!it && !vk) return;
  bool out = S.bar_top ? y < 0 : y >= f->h; /* soltado sobre la barra: se queda en la barra */
  if (vk) {
    if (moved) { if (out && button == BTN_LEFT) { tray_box_close(); bar_stat_set(vk, true); } return; }
    if (box_at(x, y) != i) return;
    Surf *bar = F.bar; int ax = F.ax, aw = F.aw;
    tray_box_close();
    bar_stat_open(vk, bar, ax, aw, button);
    return;
  }
  if (moved) { if (out && button == BTN_LEFT) { set_on_bar(it, true); tray_box_close(); } return; }
  if (box_at(x, y) != i) return;
  Surf *bar = F.bar;
  int ax = F.ax;
  tray_box_close(); /* como Windows: al usar un icono la cajita se cierra */
  item_click(it, bar, ax, button);
}
bool tray_box_drop(void) {
  if (F.down < 0) return false;
  Item *it = nth(F.down, false);
  int vk = vkind(F.down);
  F.down = -1;
  drag_icon(NULL, NULL);
  if (it) set_on_bar(it, true);
  tray_box_close();
  if (vk) bar_stat_set(vk, true);
  return true;
}
/* la cerro el compositor (clic en otra ventana): hay que destruirla igual. Antes solo se apuntaba como cerrada, y al abrirla
 * otra vez quedaba dos veces en la lista de superficies: la barra se trababa para siempre */
static void box_closed(Surf *f) { if (F.down >= 0 && F.moved) drag_icon(NULL, NULL); F.down = -1; tray_box_close(); }
void tray_box(Surf *bar, int x, int w) {
  if (F.open) { tray_box_close(); return; }
  if (!tray_hidden() || !bar->ls) return;
  popups_close();
  surf_init(&F.surf);
  F.surf.opaque = true;
  F.surf.paint = box_paint; F.surf.motion = box_motion; F.surf.leave = box_leave;
  F.surf.press = box_press; F.surf.release = box_release; F.surf.closed = box_closed;
  F.bar = bar; F.ax = x; F.aw = w; F.hover = F.down = -1; F.open = true;
  int bw, bh;
  box_size(&bw, &bh);
  surf_flyout(&F.surf, bar, x, bw, bh);
  bar_dirty_all();
}
void tray_scroll(int idx, int dir) {
  Item *it = visible(idx);
  if (it) sd_bus_call_method_async(G.user, NULL, it->bus, it->path, SNI, "Scroll", NULL, NULL, "is", -dir * 120, "vertical");
}

void tray_init(void) {
  sd_bus_add_object_vtable(G.user, NULL, "/StatusNotifierWatcher", WATCHER, WATCH_VT, NULL);
  sd_bus_match_signal(G.user, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", name_changed, NULL);
  sd_bus_request_name(G.user, WATCHER, 0);
}
