/* Bandeja del sistema (StatusNotifierItem): somos el "watcher" y el "host" a la vez.
 * Los menus de las apps (com.canonical.dbusmenu) se muestran con el mismo menu de la barra. */
#include "shell.h"
#include <time.h>

#define SNI "org.kde.StatusNotifierItem"
#define WATCHER "org.kde.StatusNotifierWatcher"

typedef struct Item {
  struct Item *next;
  char *bus, *path, *key, *id; /* id: el "Id" de la app (steam, discord...), para recordar si va en la barra o en la cajita */
  char *icon, *att_icon, *theme_path, *menu, *status;
  bool is_menu;
  uint8_t *pix;
  int pw, ph;
  pixman_image_t *img; /* icono desde los pixeles que manda la app */
  int img_px;
  sd_bus_slot *get, *sig, *act;
} Item;
static Item *items;
static int nitems;

static void item_free(Item *it) {
  sd_bus_slot_unref(it->get);
  sd_bus_slot_unref(it->sig);
  sd_bus_slot_unref(it->act);
  free(it->bus); free(it->path); free(it->key); free(it->id); free(it->icon); free(it->att_icon);
  free(it->theme_path); free(it->menu); free(it->status); free(it->pix);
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
  if (!hid_read) { char *p = path_join(G.cfg, "tray-hidden"); hid_txt = read_file(p, NULL); free(p); hid_read = true; }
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
  char *p = path_join(G.cfg, "tray-hidden"), *tmp = path_join(G.cfg, ".tray-hidden.tmp");
  FILE *f = fopen(tmp, "we");
  if (f) { fputs(n, f); fclose(f); rename(tmp, p); }
  free(p); free(tmp);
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
static int vkind(int i) { int j = i - count(false); return j >= 0 && j < bar_hidden_n() ? bar_hidden_kind(j) : 0; }
int tray_hidden(void) { return count(false) + bar_hidden_n(); }
int tray_width(void) {
  int n = tray_count();
  return n ? 18 * n + 8 * (n - 1) + 18 : 0;
}
static pixman_image_t *item_img(Item *it, int px) {
  bool att = it->status && !strcmp(it->status, "NeedsAttention") && it->att_icon && *it->att_icon;
  pixman_image_t *img = icon_get(att ? it->att_icon : it->icon, px, it->theme_path);
  if (!img && it->pix) {
    if (!it->img || it->img_px != px) {
      if (it->img) pixman_image_unref(it->img);
      it->img = icon_from_argb(it->pw, it->ph, it->pix, true, px);
      it->img_px = px;
    }
    img = it->img;
  }
  return img ? img : icon_get("application-x-executable", px, NULL);
}
static int drag_slot = -1;
void tray_drag_slot(int idx) { if (idx != drag_slot) { drag_slot = idx; bar_dirty_all(); } }
pixman_image_t *tray_img(int idx, bool bar, int px) { Item *it = nth(idx, bar); return it ? item_img(it, px) : NULL; }
void tray_paint(Ctx *c, int x, int h) {
  int i = 0;
  for (Item *it = items; it; it = it->next) {
    if (!has_icon(it) || !on_bar(it)) continue;
    if (i == drag_slot) { i++; continue; } /* se esta arrastrando: queda el hueco */
    int px = 18 * c->s;
    bool att = it->status && !strcmp(it->status, "NeedsAttention") && it->att_icon && *it->att_icon;
    pixman_image_t *img = icon_get(att ? it->att_icon : it->icon, px, it->theme_path);
    if (!img && it->pix) {
      if (!it->img || it->img_px != px) {
        if (it->img) pixman_image_unref(it->img);
        it->img = icon_from_argb(it->pw, it->ph, it->pix, true, px);
        it->img_px = px;
      }
      img = it->img;
    }
    if (!img) img = icon_get("application-x-executable", px, NULL);
    icon_draw(c, img, x + 9 + i * 26, (h - 18) / 2, 18);
    i++;
  }
}

/* ---------- propiedades del elemento ---------- */
static char *var_str(sd_bus_message *m, const char *sig) {
  const char *s = NULL;
  char *r = NULL;
  if (sd_bus_message_enter_container(m, 'v', sig) > 0) {
    if (sd_bus_message_read_basic(m, sig[0], &s) > 0 && s) r = strdup(s);
    sd_bus_message_exit_container(m);
  }
  return r;
}
static int var_int(sd_bus_message *m, const char *sig) {
  int v = 0;
  if (sd_bus_message_enter_container(m, 'v', sig) > 0) {
    sd_bus_message_read_basic(m, sig[0], &v);
    sd_bus_message_exit_container(m);
  }
  return v;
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
  if (sd_bus_message_enter_container(m, 'a', "{sv}") <= 0) return 0;
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *k, *sig;
    char t;
    sd_bus_message_read(m, "s", &k);
    sd_bus_message_peek_type(m, &t, &sig);
#define STR(name, field) else if (!strcmp(k, name) && sig && (sig[0] == 's' || sig[0] == 'o')) { free(it->field); it->field = var_str(m, sig); }
    if (0) {}
    STR("IconName", icon)
    STR("Id", id)
    STR("AttentionIconName", att_icon)
    STR("IconThemePath", theme_path)
    STR("Menu", menu)
    STR("Status", status)
    else if (!strcmp(k, "ItemIsMenu") && sig && !strcmp(sig, "b")) it->is_menu = var_int(m, "b");
    else if (!strcmp(k, "IconPixmap") && sig && !strcmp(sig, "a(iiay)")) read_pixmap(it, m);
    else sd_bus_message_skip(m, "v");
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
  if (it->status && !strcmp(it->status, "Passive")) {} /* tambien se muestran, como antes */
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
  nitems++;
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
      nitems--;
      sd_bus_emit_signal(G.user, "/StatusNotifierWatcher", WATCHER, "StatusNotifierItemUnregistered", "s", it->key);
      item_free(it);
      bar_dirty_all();
    } else p = &it->next;
  }
  return 0;
}

/* ---------- clics y menus ---------- */
typedef struct { char *bus, *menu; } MenuRef;
static struct { Surf *bar; int x; sd_bus_slot *call; } pend;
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
  sd_bus_message_enter_container(m, 'a', "{sv}");
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *k, *sig;
    char t;
    sd_bus_message_read(m, "s", &k);
    sd_bus_message_peek_type(m, &t, &sig);
    bool s = sig && !strcmp(sig, "s"), b = sig && !strcmp(sig, "b");
    if (s && !strcmp(k, "label")) label = var_str(m, "s");
    else if (s && !strcmp(k, "type")) type = var_str(m, "s");
    else if (s && !strcmp(k, "toggle-type")) toggle = var_str(m, "s");
    else if (s && !strcmp(k, "children-display")) kids = var_str(m, "s");
    else if (b && !strcmp(k, "enabled")) enabled = var_int(m, "b");
    else if (b && !strcmp(k, "visible")) vis = var_int(m, "b");
    else if (sig && !strcmp(sig, "i") && !strcmp(k, "toggle-state")) state = var_int(m, "i");
    else sd_bus_message_skip(m, "v");
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
  if (depth > 0 && vis && v->n < 60) {
    if (v->n == v->cap) v->v = realloc(v->v, sizeof(MItem) * (v->cap = v->cap ? v->cap * 2 : 16));
    bool sep = type && !strcmp(type, "separator");
    v->v[v->n++] = (MItem){sep ? strdup("") : clean_label(label ? label : ""), id, enabled && !sep, sep, toggle && *toggle, state == 1,
                           kids && !strcmp(kids, "submenu"), depth - 1};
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
  if (sd_bus_message_is_method_error(m, NULL) || !pend.bar) { ref_free(r); return 0; }
  uint32_t rev;
  Vec v = {0};
  sd_bus_message_read(m, "u", &rev);
  parse_node(m, 0, &v);
  /* sin separadores al principio, al final ni repetidos */
  int n = 0;
  for (int i = 0; i < v.n; i++) {
    if (v.v[i].sep && (n == 0 || v.v[n - 1].sep)) { free(v.v[i].label); continue; }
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
  pend.call = sd_bus_slot_unref(pend.call);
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
  if (button == 0x111 || (button == 0x110 && it->is_menu)) open_menu(it);
  else if (button == 0x110) {
    it->act = sd_bus_slot_unref(it->act);
    sd_bus_call_method_async(G.user, &it->act, it->bus, it->path, SNI, "Activate", activated, it, "ii", 0, 0);
  } else if (button == 0x112) sd_bus_call_method_async(G.user, NULL, it->bus, it->path, SNI, "SecondaryActivate", NULL, NULL, "ii", 0, 0);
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
static void box_close(void) {
  if (!F.open) return;
  F.open = false;
  surf_destroy(&F.surf);
  bar_dirty_all();
}
static int box_at(int x, int y) {
  int n = tray_hidden(), cols = box_cols(n);
  if (x < 4 || y < 4) return -1;
  int i = (y - 4) / CELL * cols + (x - 4) / CELL;
  return (x - 4) / CELL < cols && i < n ? i : -1;
}
static void box_paint(Surf *f, Ctx *c) {
  fill(c, 0, 0, f->w, f->h, 0xff7a7a7a);
  fill(c, 1, 1, f->w - 2, f->h - 2, C_MENU);
  int n = tray_hidden(), cols = box_cols(n), px = 18 * c->s;
  for (int i = 0; i < n; i++) {
    Item *it = nth(i, false);
    int x = 4 + i % cols * CELL, y = 4 + i / cols * CELL;
    if (i == F.hover) fill(c, x, y, CELL, CELL, C_MENU_HOT);
    if (F.moved && i == F.down) continue; /* se esta arrastrando */
    pixman_image_t *img = it ? item_img(it, px) : vkind(i) ? bar_stat_img(vkind(i), px) : NULL;
    if (img) icon_draw(c, img, x + (CELL - 18) / 2, y + (CELL - 18) / 2, 18);
  }
}
static void box_size(int *w, int *h) {
  int n = MAX(tray_hidden(), 1), cols = box_cols(n), rows = (n + cols - 1) / cols;
  *w = cols * CELL + 8; *h = rows * CELL + 8;
}
static void box_motion(Surf *f, int x, int y) {
  if (F.down >= 0 && !F.moved && (abs(x - F.x0) > 6 || abs(y - F.y0) > 6)) {
    F.moved = true;
    Item *it = nth(F.down, false);
    int k = vkind(F.down);
    drag_icon(f, it ? item_img(it, 18 * f->scale) : k ? bar_stat_img(k, 18 * f->scale) : NULL);
    surf_dirty(f);
  }
  int i = F.down >= 0 ? F.down : box_at(x, y);
  if (i != F.hover) { F.hover = i; surf_dirty(f); }
}
static void box_leave(Surf *f) {
  /* arrastrar un icono fuera de la cajita (hacia la barra) lo deja en la barra; labwc no avisa al soltar fuera de ella */
  if (F.down >= 0) { drag_icon(NULL, NULL); tray_box_drop(); return; }
  if (F.hover >= 0) { F.hover = -1; surf_dirty(f); }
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
    if (moved) { if (out && button == 0x110) { box_close(); bar_stat_set(vk, true); } return; }
    if (box_at(x, y) != i) return;
    Surf *bar = F.bar; int ax = F.ax, aw = F.aw;
    box_close();
    bar_stat_open(vk, bar, ax, aw, button);
    return;
  }
  if (moved) { if (out && button == 0x110) { set_on_bar(it, true); box_close(); } return; }
  if (box_at(x, y) != i) return;
  Surf *bar = F.bar;
  int ax = F.ax;
  box_close(); /* como Windows: al usar un icono la cajita se cierra */
  item_click(it, bar, ax, button);
}
bool tray_box_drop(void) {
  if (F.down < 0) return false;
  Item *it = nth(F.down, false);
  int vk = vkind(F.down);
  F.down = -1;
  drag_icon(NULL, NULL);
  if (it) set_on_bar(it, true);
  box_close();
  if (vk) bar_stat_set(vk, true);
  return true;
}
/* la cerro el compositor (clic en otra ventana): hay que destruirla igual. Antes solo se apuntaba como cerrada, y al abrirla
 * otra vez quedaba dos veces en la lista de superficies: la barra se trababa para siempre */
static void box_closed(Surf *f) { if (F.down >= 0 && F.moved) drag_icon(NULL, NULL); F.down = -1; box_close(); }
void tray_box(Surf *bar, int x, int w) {
  if (F.open) { box_close(); return; }
  if (!tray_hidden() || !bar->ls) return;
  surf_init(&F.surf);
  F.surf.paint = box_paint; F.surf.motion = box_motion; F.surf.leave = box_leave;
  F.surf.press = box_press; F.surf.release = box_release; F.surf.closed = box_closed;
  F.bar = bar; F.ax = x; F.aw = w; F.hover = F.down = -1; F.open = true;
  int bw, bh;
  box_size(&bw, &bh);
  surf_popup(&F.surf, bar, x, 0, w, BAR_H, bw, bh, !S.bar_top);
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
