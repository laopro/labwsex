/* settings/shortcuts.c: pagina de atajos: propios y de fabrica, escritos en rc.xml */
#include "settings/settings.h"

static void keys_fill(void);

/* Settings > Keyboard & mouse (idiomas) y Settings > Shortcuts.
 * Los atajos propios se guardan en ~/.config/labwc/shortcuts (las actualizaciones no lo tocan) y
 * "labwc-settings keys" (lo llama apply) los escribe en un bloque aparte al final de <keyboard> en rc.xml.
 *   d <TAB> tecla-original <TAB> tecla-nueva (vacia = desactivado)
 *   c <TAB> tecla <TAB> comando */

#define KB_BEGIN "    <!-- mis-atajos: inicio (Settings > Shortcuts) -->\n"
#define KB_END "    <!-- mis-atajos: fin -->\n"
GPtrArray *shortcuts, *base_shortcuts;

/* "S-W-x" y "W-S-X" son el mismo atajo */
static char *kb_norm(const char *k) {
  int m = 0;
  while (k[0] && k[1] == '-' && k[2]) {
    const char *p = strchr("WCAS", g_ascii_toupper(k[0]));
    if (!p) break;
    m |= 1 << (p - "WCAS");
    k += 2;
  }
  char *low = g_ascii_strdown(k, -1), *r = g_strdup_printf("%d %s", m, low);
  g_free(low);
  return r;
}
gboolean kb_same(const char *a, const char *b) {
  char *x = kb_norm(a), *y = kb_norm(b);
  gboolean r = !strcmp(x, y);
  g_free(x); g_free(y);
  return r;
}
gboolean kb_valid(const char *k) {
  if (!*k) return FALSE;
  for (; *k; k++) if (!g_ascii_isalnum(*k) && *k != '-' && *k != '_') return FALSE;
  return TRUE;
}
static void short_free(gpointer p) { Short *s = p; g_free(s->key); g_free(s->val); g_free(s); }
static void base_free(gpointer p) { Base *b = p; g_free(b->key); g_free(b->xml); g_free(b); }
void short_add(char type, const char *key, const char *val) {
  Short *s = g_new(Short, 1);
  s->type = type; s->key = g_strdup(key); s->val = g_strdup(val);
  g_ptr_array_add(shortcuts, s);
}
static void shorts_load(const char *dir) {
  shortcuts = g_ptr_array_new_with_free_func(short_free);
  char *p = g_build_filename(dir, "shortcuts", NULL), *t = NULL;
  if (g_file_get_contents(p, &t, NULL, NULL)) {
    char **l = g_strsplit(t, "\n", -1);
    for (int i = 0; l[i]; i++) {
      char **f = g_strsplit(l[i], "\t", 3);
      if (g_strv_length(f) == 3 && (f[0][0] == 'c' || (f[0][0] == 'd' && kb_valid(f[2]))) && kb_valid(f[1]))
        short_add(f[0][0], f[1], f[2]);
      g_strfreev(f);
    }
    g_strfreev(l);
  }
  g_free(p); g_free(t);
}
/* rc.xml sin nuestro bloque */
static char *rc_clean(const char *rc) {
  const char *a = strstr(rc, KB_BEGIN), *z = a ? strstr(a, KB_END) : NULL;
  if (!z) return g_strdup(rc);
  char *head = g_strndup(rc, a - rc), *r = g_strconcat(head, z + strlen(KB_END), NULL);
  g_free(head);
  return r;
}
static void bases_load(const char *rc) {
  base_shortcuts = g_ptr_array_new_with_free_func(base_free);
  const char *p = rc, *end = strstr(rc, "</keyboard>");
  while (end && (p = strstr(p, "<keybind ")) && p < end) {
    const char *z = strstr(p, "</keybind>"), *k = strstr(p, "key=\""), *q = k ? strchr(k + 5, '"') : NULL;
    if (!z || !q || q > z) break;
    z += strlen("</keybind>");
    Base *b = g_new(Base, 1);
    b->key = g_strndup(k + 5, q - k - 5);
    b->xml = g_strndup(p, z - p);
    g_ptr_array_add(base_shortcuts, b);
    p = z;
  }
}
static Base *base_find(const char *key) {
  for (guint i = 0; i < base_shortcuts->len; i++) if (kb_same(((Base *)base_shortcuts->pdata[i])->key, key)) return base_shortcuts->pdata[i];
  return NULL;
}
/* Settings > Personalization > Switch windows with. Solo Super: lo que se hacia con Alt pasa a Super (lo del raton, en apply.d/windows.sh).
 * La de Super es una copia de la de Alt, para que hagan lo mismo. Una tecla sin acciones le llega a la ventana.
 * Va antes que los atajos de cada quien: si alguien uso Super+Tab para otra cosa, gana lo suyo */
static const char *const ALT_SUPER[][2] = {{"A-Tab", "W-Tab"}, {"A-S-Tab", "W-S-Tab"}, {"A-F4", "W-F4"}};
static void tab_keys(GString *out, const char *tab) {
  gboolean super = !strcmp(tab, "super"), alt = !strcmp(tab, "alt");
  for (guint i = 0; i < G_N_ELEMENTS(ALT_SUPER); i++) {
    const char *a = ALT_SUPER[i][0], *w = ALT_SUPER[i][1];
    gboolean is_tab = g_str_has_suffix(a, "Tab");
    Base *b = base_find(a);
    if (!b || (!super && !is_tab)) continue; /* sin b: la quito de su rc.xml, no meterse */
    if (alt) g_string_append_printf(out, "    <keybind key=\"%s\"></keybind>\n", w);
    else if (!short_default(a)) g_string_append_printf(out, "    <keybind key=\"%s%s\n", w, strchr(strstr(b->xml, "key=\"") + 5, '"'));
    if (super) g_string_append_printf(out, "    <keybind key=\"%s\"></keybind>\n", a);
  }
}
/* la tecla que hace de verdad lo de "key", para la lista de atajos */
const char *tab_key(const char *key) {
  char *tab = cfg_str("alttab", "keys", "both");
  for (guint i = 0; i < G_N_ELEMENTS(ALT_SUPER); i++) {
    if (!strcmp(tab, "super") && kb_same(ALT_SUPER[i][0], key)) key = ALT_SUPER[i][1];
    else if (!strcmp(tab, "alt") && kb_same(ALT_SUPER[i][1], key)) key = ALT_SUPER[i][0];
  }
  g_free(tab);
  return key;
}
int keys_apply(const char *dir, const char *tab) {
  char *path = g_build_filename(dir, "rc.xml", NULL), *old = NULL;
  if (!g_file_get_contents(path, &old, NULL, NULL)) return 1;
  char *rc = rc_clean(old);
  shorts_load(dir);
  bases_load(rc);
  GString *none = g_string_new(NULL), *add = g_string_new(NULL);
  tab_keys(none, tab);
  for (guint i = 0; i < shortcuts->len; i++) {
    Short *s = shortcuts->pdata[i];
    if (s->type == 'd') {
      Base *b = base_find(s->key);
      if (!b) continue; /* el atajo original ya no existe */
      g_string_append_printf(none, "    <keybind key=\"%s\"><action name=\"None\"/></keybind>\n", b->key);
      if (*s->val) {
        const char *k = strstr(b->xml, "key=\""), *q = strchr(k + 5, '"');
        g_string_append(add, "    ");
        g_string_append_len(add, b->xml, k + 5 - b->xml);
        g_string_append(add, s->val);
        g_string_append(add, q);
        g_string_append_c(add, '\n');
      }
    } else {
      char *c = g_markup_escape_text(s->val, -1);
      g_string_append_printf(add, "    <keybind key=\"%s\"><action name=\"Execute\" command=\"%s\"/></keybind>\n", s->key, c);
      g_free(c);
    }
  }
  char *at = strstr(rc, "</keyboard>");
  if (at && (none->len || add->len)) {
    while (at > rc && at[-1] == ' ') at--;
    char *head = g_strndup(rc, at - rc), *n = g_strconcat(head, KB_BEGIN, none->str, add->str, KB_END, at, NULL);
    g_free(head); g_free(rc);
    rc = n;
  }
  int r = strcmp(rc, old) && !g_file_set_contents(path, rc, -1, NULL);
  g_string_free(none, TRUE); g_string_free(add, TRUE);
  g_free(rc); g_free(old); g_free(path);
  return r;
}

static GtkWidget *keys_box;
static gboolean keys_refill(gpointer u) { keys_fill(); return G_SOURCE_REMOVE; }
static void keys_save(void) {
  GString *t = g_string_new(NULL);
  for (guint i = 0; i < shortcuts->len; i++) {
    Short *s = shortcuts->pdata[i];
    g_string_append_printf(t, "%c\t%s\t%s\n", s->type, s->key, s->val);
  }
  char *p = g_build_filename(cfg_dir, "shortcuts", NULL);
  g_file_set_contents(p, t->str, -1, NULL);
  g_free(p);
  g_string_free(t, TRUE);
  cfg_changed(TRUE);
  g_idle_add(keys_refill, NULL); /* la lista se rehace fuera de la senal del boton pulsado */
}
static void base_edit(GtkWidget *w, Base *b) {
  char *k = capture_dialog(w, base_name(b->key) ? base_name(b->key) : b->key, b, NULL);
  if (!k) return;
  key_free(k, b);
  default_set(b->key, k);
  g_free(k);
  keys_save();
}
static void base_reset(GtkWidget *w, Base *b) {
  Base *other = NULL;
  key_free(b->key, b);
  key_user(b->key, b, &other, NULL);
  if (other) default_set(other->key, NULL); /* si otro del sistema tenia esa tecla, tambien vuelve a la suya */
  default_set(b->key, NULL);
  keys_save();
}
static void custom_edit(GtkWidget *w, Short *s) {
  char *k = capture_dialog(w, s->val, s, NULL);
  if (!k) return;
  key_free(k, s);
  g_free(s->key);
  s->key = k;
  keys_save();
}
static void custom_del(GtkWidget *w, Short *s) { g_ptr_array_remove(shortcuts, s); keys_save(); }
static void custom_add(GtkWidget *w, gpointer u) {
  char *cmd = NULL, *k = capture_dialog(w, "New shortcut", NULL, &cmd);
  if (k && cmd && *cmd) { key_free(k, NULL); short_add('c', k, cmd); keys_save(); }
  g_free(k); g_free(cmd);
}
GtkWidget *ui_small_button(const char *label, const char *tip, GCallback cb, gpointer data) {
  GtkWidget *b = gtk_button_new_with_label(label);
  gtk_widget_set_tooltip_text(b, tip);
  g_signal_connect(b, "clicked", cb, data);
  return b;
}
static void key_row(const char *title, const char *key, GCallback edit, GCallback second, const char *s_label, const char *s_tip, gpointer data) {
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  char *l = kb_label(key);
  GtkWidget *b = ui_small_button(l, "Change", edit, data);
  gtk_widget_set_size_request(b, 190, -1);
  gtk_box_pack_start(GTK_BOX(h), b, FALSE, FALSE, 0);
  if (second) {
    GtkWidget *x = ui_small_button(s_label, s_tip, second, data);
    gtk_widget_set_size_request(x, 40, -1);
    gtk_box_pack_start(GTK_BOX(h), x, FALSE, FALSE, 0);
  } else {
    GtkWidget *x = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_size_request(x, 40, -1);
    gtk_box_pack_start(GTK_BOX(h), x, FALSE, FALSE, 0);
  }
  ui_row(keys_box, title, NULL, h);
  g_free(l);
}
static void keys_fill(void) {
  GList *old = gtk_container_get_children(GTK_CONTAINER(keys_box));
  for (GList *l = old; l; l = l->next) if (g_object_get_data(l->data, "title") == NULL) gtk_widget_destroy(l->data);
  g_list_free(old);
  ui_section(keys_box, "My shortcuts");
  for (guint i = 0; i < shortcuts->len; i++) {
    Short *s = shortcuts->pdata[i];
    if (s->type == 'c') key_row(s->val, s->key, G_CALLBACK(custom_edit), G_CALLBACK(custom_del), "✕", "Remove", s);
  }
  GtkWidget *add = ui_small_button("Add shortcut...", NULL, G_CALLBACK(custom_add), NULL);
  gtk_widget_set_halign(add, GTK_ALIGN_START);
  gtk_box_pack_start(GTK_BOX(keys_box), add, FALSE, FALSE, 2);
  ui_section(keys_box, "System shortcuts (can be changed, not removed)");
  for (guint i = 0; i < base_shortcuts->len; i++) {
    Base *b = base_shortcuts->pdata[i];
    const char *n = base_name(b->key);
    if (!n) continue; /* teclas fisicas de volumen, brillo... */
    gboolean mod = short_default(b->key) != NULL;
    /* atajos del sistema: se pueden cambiar, no quitar */
    key_row(n, base_current(b), G_CALLBACK(base_edit), mod ? G_CALLBACK(base_reset) : NULL, "↺", "Back to the original", b);
  }
  gtk_widget_show_all(keys_box);
}
void shortcuts_page(GtkWidget *box) {
  char *p = g_build_filename(cfg_dir, "rc.xml", NULL), *t = NULL;
  g_file_get_contents(p, &t, NULL, NULL);
  char *rc = rc_clean(t ? t : "");
  shorts_load(cfg_dir);
  bases_load(rc);
  g_free(rc); g_free(t); g_free(p);
  keys_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_box_pack_start(GTK_BOX(box), keys_box, FALSE, FALSE, 0);
  keys_fill();
}
