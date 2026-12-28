/* bar/tray.c: bandeja del sistema (StatusNotifierItem), sus menus, y cuales van en la barra y en que orden */
/* Bandeja del sistema (StatusNotifierItem): somos el "watcher" y el "host" a la vez.
 * Los menus de las apps (com.canonical.dbusmenu) se muestran con el mismo menu de la barra. */
#include "bar/bar.h"
#include <limits.h>

#define SNI "org.kde.StatusNotifierItem"
#define WATCHER "org.kde.StatusNotifierWatcher"

typedef struct TrayItem {
  struct TrayItem *next;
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
static char *hid_txt, *ord_txt;
static bool hid_read, ord_read;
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
TrayItem *tray_at(int idx, bool bar) { /* el idx-esimo de la barra (bar) o de la cajita */
  int i = 0;
  for (Item *it = items; it; it = it->next)
    if (has_icon(it) && on_bar(it) == bar && i++ == idx) return it;
  return NULL;
}
bool tray_on_bar(TrayItem *it) { return on_bar(it); }
int tray_count(bool bar) {
  int n = 0;
  for (Item *it = items; it; it = it->next) n += has_icon(it) && on_bar(it) == bar;
  return n;
}
int tray_width(void) {
  int n = tray_count(true);
  return n ? 24 * n + 8 : 0;
}
/* ---------- orden: ~/.config/labwc/tray-order, un "Id" por linea; los que no estan van al final ---------- */
static int rank(Item *it) {
  if (!ord_read) { ord_txt = read_in(G.cfg, "tray-order"); ord_read = true; }
  const char *id = item_id(it);
  size_t l = strlen(id);
  int n = 0;
  for (const char *p = ord_txt; p && *p; n++) {
    const char *e = p + strcspn(p, "\n");
    if ((size_t)(e - p) == l && !strncmp(p, id, l)) return n;
    p = *e ? e + 1 : e;
  }
  return INT_MAX;
}
static void put_before(Item *it, Item *before) { /* NULL: al final */
  Item **p = &items;
  while (*p && *p != it) p = &(*p)->next;
  if (*p) *p = it->next;
  for (p = &items; *p && *p != before;) p = &(*p)->next;
  it->next = *p;
  *p = it;
}
static void put_in_order(Item *it) {
  int r = rank(it);
  Item *o = items;
  while (o && (o == it || rank(o) <= r)) o = o->next;
  if (r < INT_MAX) put_before(it, o);
}
static void order_save(void) { /* los de apps cerradas conservan su lugar */
  char *old = ord_txt, *rest = old, *l, *n = NULL;
  size_t len;
  FILE *f = open_memstream(&n, &len);
  Item *it = items;
  while ((l = strsep(&rest, "\n"))) {
    if (!*l) continue;
    bool here = false;
    for (Item *o = items; o; o = o->next) here |= !strcmp(item_id(o), l);
    if (!here) fprintf(f, "%s\n", l);
    else if (it) { fprintf(f, "%s\n", item_id(it)); it = it->next; }
  }
  for (; it; it = it->next) fprintf(f, "%s\n", item_id(it));
  fclose(f);
  free(old);
  ord_txt = n;
  save_cfg("tray-order", n);
}
void tray_move(TrayItem *it, bool bar, int pos) { /* pos: delante del que ocupa ese lugar en la barra o en la cajita */
  Item *before = tray_at(pos, bar);
  if (before != it) { put_before(it, before); order_save(); }
  set_on_bar(it, bar);
  bar_dirty_all();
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
pixman_image_t *tray_img(TrayItem *it, int px) { return item_img(it, px); }
void tray_paint(Ctx *c, int x, int h, int mark) { /* mark: delante de cual caeria el que se arrastra (-1: ninguno) */
  int n = tray_count(true);
  for (int i = 0; i < n; i++) icon_draw(c, item_img(tray_at(i, true), 16 * c->s), x + 8 + i * 24, (h - 16) / 2, 16);
  if (mark >= 0) fill(c, x + 4 + MIN(mark, n) * 24, 4, 1, h - 8, C_FG);
}
const char *tray_tip(int idx, bool bar) { /* el globo que pide la app; si no, su nombre */
  Item *it = tray_at(idx, bar);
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
  bool first = !it->id;
  for (const char *k = NULL; bus_next(m, "sv", &k);) {
    char **s = !strcmp(k, "IconName") ? &it->icon : !strcmp(k, "Id") ? &it->id : !strcmp(k, "AttentionIconName") ? &it->att_icon
               : !strcmp(k, "IconThemePath") ? &it->theme_path : !strcmp(k, "Menu") ? &it->menu : !strcmp(k, "Status") ? &it->status
               : !strcmp(k, "Title") ? &it->title : NULL;
    if (s) { free(*s); *s = bus_str(m); }
    else if (!strcmp(k, "ItemIsMenu")) it->is_menu = bus_int(m, "b", it->is_menu);
    else if (!strcmp(k, "IconPixmap")) read_pixmap(it, m);
    else if (!strcmp(k, "ToolTip")) read_tip(it, m);
  }
  if (first) put_in_order(it);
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
      tray_box_gone(it);
      sd_bus_emit_signal(G.user, "/StatusNotifierWatcher", WATCHER, "StatusNotifierItemUnregistered", "s", it->key);
      item_free(it);
      bar_dirty_all();
    } else p = &it->next;
  }
  return 0;
}

/* ---------- clics y menus ---------- */
typedef struct { char *bus, *menu; } MenuRef;
static struct { Surf *from; int x, w; sd_bus_slot *call; MenuRef *ref; } pend; /* ref: de quien es el menu pedido */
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
  if (sd_bus_message_is_method_error(m, NULL) || !surf_alive(pend.from)) { ref_free(r); return 0; } /* quitaron esa pantalla mientras contestaba */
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
  menu_show(pend.from, pend.x, pend.w, v.v, n, menu_clicked, r, ref_free);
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
void tray_click(TrayItem *it, Surf *from, int x, int w, uint32_t button) { /* from: la barra o la cajita; x y w: donde esta el icono */
  pend.from = from; pend.x = x; pend.w = w;
  if (button == BTN_RIGHT || (button == BTN_LEFT && it->is_menu)) open_menu(it);
  else if (button == BTN_LEFT) {
    it->act = sd_bus_slot_unref(it->act);
    sd_bus_call_method_async(G.user, &it->act, it->bus, it->path, SNI, "Activate", activated, it, "ii", 0, 0);
  } else if (button == BTN_MIDDLE) sd_bus_call_method_async(G.user, NULL, it->bus, it->path, SNI, "SecondaryActivate", NULL, NULL, "ii", 0, 0);
}
void tray_scroll(int idx, int dir) {
  Item *it = tray_at(idx, true);
  if (it) sd_bus_call_method_async(G.user, NULL, it->bus, it->path, SNI, "Scroll", NULL, NULL, "is", -dir * 120, "vertical");
}

void tray_init(void) {
  sd_bus_add_object_vtable(G.user, NULL, "/StatusNotifierWatcher", WATCHER, WATCH_VT, NULL);
  sd_bus_match_signal(G.user, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", name_changed, NULL);
  sd_bus_request_name(G.user, WATCHER, 0);
}
