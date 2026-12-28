/* settings/shortcuts.c: pagina de atajos: propios y de fabrica, escritos en rc.xml */
#include "settings/settings.h"

static gboolean keys_fill(gpointer u);

/* Settings > Keyboard & mouse (idiomas) y Settings > Shortcuts.
 * Los atajos propios se guardan en ~/.config/labwc/shortcuts (las actualizaciones no lo tocan) y
 * "labwc-settings keys" (lo llama apply) los escribe en un bloque aparte al final de <keyboard> en rc.xml.
 *   d <TAB> tecla-original <TAB> tecla-nueva (vacia = desactivado)
 *   c <TAB> tecla <TAB> comando */

#define KB_BEGIN "    <!-- mis-atajos: inicio (Settings > Shortcuts) -->\n"
#define KB_END "    <!-- mis-atajos: fin -->\n"
GPtrArray *shortcuts, *base_shortcuts;

/* "S-W-x" y "W-S-X" son el mismo atajo */
static int kb_modifiers(const char **key) {
  static const char modifiers[] = "WCAS";
  int mask = 0;
  const char *k = *key;
  while (k[0] && k[1] == '-' && k[2]) {
    const char *p = strchr(modifiers, g_ascii_toupper(k[0]));
    if (!p) break;
    mask |= 1 << (p - modifiers);
    k += 2;
  }
  *key = k;
  return mask;
}
gboolean kb_same(const char *a, const char *b) {
  return kb_modifiers(&a) == kb_modifiers(&b) && !g_ascii_strcasecmp(a, b);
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
      if (g_strv_length(f) == 3 && (f[0][0] == 'c' || (f[0][0] == 'd' && (!*f[2] || kb_valid(f[2])))) && kb_valid(f[1]))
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
int keys_apply(const char *dir) {
  char *path = g_build_filename(dir, "rc.xml", NULL), *old = NULL;
  if (!g_file_get_contents(path, &old, NULL, NULL)) return 1;
  char *rc = rc_clean(old);
  shorts_load(dir);
  bases_load(rc);
  GString *none = g_string_new(NULL), *add = g_string_new(NULL);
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
  rc = mice_apply(dir, rc);
  int r = strcmp(rc, old) && !g_file_set_contents(path, rc, -1, NULL);
  g_string_free(none, TRUE); g_string_free(add, TRUE);
  g_free(rc); g_free(old); g_free(path);
  return r;
}

static GtkWidget *keys_box;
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
  cfg_reload(); /* cfg_changed escribe settings.ini: que no regrese a lo de antes lo que haya cambiado la barra */
  cfg_changed(TRUE);
  g_idle_add(keys_fill, NULL); /* la lista se rehace fuera de la senal del boton pulsado */
}
static void base_edit(GtkWidget *w, Base *b) {
  char *k = capture_dialog(w, base_name(b->key), b, NULL, NULL);
  if (!k) return;
  key_free(k, b);
  default_set(b->key, k);
  g_free(k);
  keys_save();
}
static void base_reset(GtkWidget *w, Base *b) {
  Base *other = NULL;
  default_set(b->key, NULL);
  key_user(b->key, b, &other, NULL);
  if (other) { default_set(other->key, NULL); key_free(other->key, other); } /* si otro del sistema tenia esa tecla, tambien vuelve a la suya */
  key_free(b->key, b);
  keys_save();
}
static void custom_edit(GtkWidget *w, Short *s) {
  char *cmd = g_strdup(s->val), *k = capture_dialog(w, "Edit shortcut", s, s->key, &cmd);
  if (k) {
    key_free(k, s);
    g_free(s->key); g_free(s->val);
    s->key = k; s->val = g_steal_pointer(&cmd);
    keys_save();
  }
  g_free(cmd);
}
static void custom_del(GtkWidget *w, Short *s) { g_ptr_array_remove(shortcuts, s); keys_save(); }
static void custom_add(GtkWidget *w, gpointer u) {
  char *cmd = NULL, *k = capture_dialog(w, "New shortcut", NULL, NULL, &cmd);
  if (k) { key_free(k, NULL); short_add('c', k, cmd); keys_save(); }
  g_free(k); g_free(cmd);
}
static void base_reset_all(GtkWidget *w, gpointer u) {
  for (guint i = shortcuts->len; i--;) {
    Short *s = shortcuts->pdata[i];
    if (s->type != 'd') continue;
    char *key = g_strdup(s->key);
    g_ptr_array_remove_index(shortcuts, i);
    for (guint c = shortcuts->len; c--;) { /* uno propio que estaba usando esa tecla */
      Short *o = shortcuts->pdata[c];
      if (o->type == 'c' && kb_same(o->key, key)) { g_ptr_array_remove_index(shortcuts, c); if (c < i) i--; }
    }
    g_free(key);
  }
  keys_save();
}
GtkWidget *ui_small_button(const char *label, const char *tip, GCallback cb, gpointer data) {
  GtkWidget *b = gtk_button_new_with_label(label);
  gtk_widget_set_tooltip_text(b, tip);
  g_signal_connect(b, "clicked", cb, data);
  return b;
}
static void key_row(const char *title, const char *sub, const char *key, GCallback edit, GCallback second, const char *s_label, const char *s_tip,
                    gpointer data) {
  char *l = kb_label(key);
  GtkWidget *b = ui_small_button(l, "Click to change it", edit, data), *x = ui_small_button(s_label, second ? s_tip : NULL, second ? second : edit, data);
  gtk_widget_set_size_request(b, 190, -1);
  if (!second) { gtk_widget_set_opacity(x, 0); gtk_widget_set_sensitive(x, FALSE); } /* invisible: solo para que todo quede alineado */
  ui_item(keys_box, title, sub, ui_hbox(b, x));
  g_free(l);
}
static gboolean keys_fill(gpointer u) {
  GList *old = gtk_container_get_children(GTK_CONTAINER(keys_box));
  g_list_free_full(old, (GDestroyNotify)gtk_widget_destroy);
  gboolean changed = FALSE;
  ui_text_row(keys_box, "Click a shortcut and press the new keys.");
  ui_section(keys_box, "My shortcuts");
  for (guint i = 0; i < shortcuts->len; i++) {
    Short *s = shortcuts->pdata[i];
    changed |= s->type == 'd';
    if (s->type != 'c') continue;
    const char *name = command_name(s->val);
    key_row(name, strchr(s->val, ' ') ? s->val : NULL, s->key, G_CALLBACK(custom_edit), G_CALLBACK(custom_del), "✕", "Remove", s);
  }
  GtkWidget *add = ui_small_button("Add shortcut...", NULL, G_CALLBACK(custom_add), NULL);
  gtk_widget_set_halign(add, GTK_ALIGN_START);
  gtk_box_pack_start(GTK_BOX(keys_box), add, FALSE, FALSE, 2);
  const char *group = NULL;
  for (const KeyName *n = KEY_NAMES; n->key; n++) {
    Base *b = base_find(n->key);
    if (!b) continue; /* no esta en su rc.xml */
    gboolean mod = short_default(b->key) != NULL, bar = !strcmp(n->group, TASKBAR_KEYS);
    if (g_strcmp0(group, n->group)) {
      ui_section(keys_box, group = n->group);
      if (bar) ui_text_row(keys_box, "Super + 1 to 9 opens the app in that place of the taskbar.");
    }
    if (bar && !mod) continue; /* nueve renglones iguales: solo los que cambiaron */
    key_row(n->name, NULL, base_current(b), G_CALLBACK(base_edit), mod ? G_CALLBACK(base_reset) : NULL, "↺", "Back to the original", b);
  }
  if (changed) {
    ui_section(keys_box, "Reset");
    GtkWidget *all = ui_small_button("Restore the original shortcuts", "Yours stay, unless they use the same keys", G_CALLBACK(base_reset_all), NULL);
    gtk_widget_set_halign(all, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(keys_box), all, FALSE, FALSE, 2);
  }
  gtk_widget_show_all(keys_box);
  return G_SOURCE_REMOVE;
}
void pg_shortcuts(GtkWidget *box) {
  char *p = g_build_filename(cfg_dir, "rc.xml", NULL), *t = NULL;
  g_file_get_contents(p, &t, NULL, NULL);
  char *rc = rc_clean(t ? t : "");
  shorts_load(cfg_dir);
  bases_load(rc);
  g_free(rc); g_free(t); g_free(p);
  keys_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_box_pack_start(GTK_BOX(box), keys_box, FALSE, FALSE, 0);
  keys_fill(NULL);
}
