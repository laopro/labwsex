/* settings/keyboard_languages.c: lista de idiomas del teclado en Settings */
#include "settings/settings.h"

static void lang_fill(void);

/* ---------- idiomas del teclado ---------- */
typedef struct { char *id, *name, *layout; } Xkb;
static GPtrArray *xkb_l, *xkb_v;
static GtkWidget *lang_box;
static GPtrArray *kb_langs; /* "layout\tvariante" */
static gint xkb_cmp(gconstpointer a, gconstpointer b) { return g_utf8_collate((*(Xkb **)a)->name, (*(Xkb **)b)->name); }
static void xkb_load(void) {
  xkb_l = g_ptr_array_new(); xkb_v = g_ptr_array_new();
  char *t = NULL;
  if (!g_file_get_contents("/usr/share/X11/xkb/rules/evdev.lst", &t, NULL, NULL)) return;
  char **l = g_strsplit(t, "\n", -1);
  int sec = 0;
  for (int i = 0; l[i]; i++) {
    if (l[i][0] == '!') { sec = !strncmp(l[i], "! layout", 8) ? 1 : !strncmp(l[i], "! variant", 9) ? 2 : 0; continue; }
    if (!sec) continue;
    char *s = g_strstrip(l[i]), *sp = strchr(s, ' ');
    if (!sp) continue;
    *sp++ = 0;
    char *d = g_strstrip(sp);
    Xkb *x = g_new0(Xkb, 1);
    x->id = g_strdup(s);
    if (sec == 2) {
      char *c = strstr(d, ": ");
      if (!c) { g_free(x->id); g_free(x); continue; }
      x->layout = g_strndup(d, c - d);
      d = c + 2;
    }
    x->name = g_strdup(d);
    g_ptr_array_add(sec == 1 ? xkb_l : xkb_v, x);
  }
  g_strfreev(l); g_free(t);
  g_ptr_array_sort(xkb_l, xkb_cmp);
}
static gboolean lang_refill(gpointer u) { lang_fill(); return G_SOURCE_REMOVE; }
static void lang_save(void) {
  GString *l = g_string_new(NULL), *v = g_string_new(NULL);
  for (guint i = 0; i < kb_langs->len; i++) {
    char **f = g_strsplit(kb_langs->pdata[i], "\t", 2);
    g_string_append_printf(l, "%s%s", i ? "," : "", f[0]);
    g_string_append_printf(v, "%s%s", i ? "," : "", f[1] ? f[1] : "");
    g_strfreev(f);
  }
  /* una sola variante vacia se guardaria como "sin ajuste": la coma la mantiene vacia */
  if (!v->len) g_string_assign(v, ",");
  g_key_file_set_string(cfg_file, "keyboard", "layouts", l->str);
  g_key_file_set_string(cfg_file, "keyboard", "variants", v->str);
  g_string_free(l, TRUE); g_string_free(v, TRUE);
  cfg_changed(TRUE);
  g_idle_add(lang_refill, NULL);
}
static void lang_set(guint i, const char *layout, const char *variant) {
  g_free(kb_langs->pdata[i]);
  kb_langs->pdata[i] = g_strdup_printf("%s\t%s", layout, variant);
}
static void lang_layout(GtkComboBox *c, gpointer i) {
  lang_set(GPOINTER_TO_UINT(i), gtk_combo_box_get_active_id(c), "");
  lang_save();
}
static void lang_variant(GtkComboBox *c, gpointer i) {
  char **f = g_strsplit(kb_langs->pdata[GPOINTER_TO_UINT(i)], "\t", 2);
  const char *id = gtk_combo_box_get_active_id(c);
  lang_set(GPOINTER_TO_UINT(i), f[0], id ? id : "");
  g_strfreev(f);
  lang_save();
}
static void lang_del(GtkWidget *w, gpointer i) { g_ptr_array_remove_index(kb_langs, GPOINTER_TO_UINT(i)); lang_save(); }
static void lang_add(GtkWidget *w, gpointer u) {
  static const char *const choices[] = {"us\t", "latam\t", "es\t", "gb\t"};
  for (guint n = 0; n < G_N_ELEMENTS(choices); n++) {
    if (g_ptr_array_find_with_equal_func(kb_langs, choices[n], g_str_equal, NULL)) continue;
    g_ptr_array_add(kb_langs, g_strdup(choices[n]));
    lang_save();
    return;
  }
}
static GtkWidget *narrow_combo(void) {
  GtkWidget *c = gtk_combo_box_text_new();
  GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(c));
  if (cells) g_object_set(cells->data, "ellipsize", PANGO_ELLIPSIZE_END, "width-chars", 18, "max-width-chars", 18, NULL);
  g_list_free(cells);
  return c;
}
static void lang_fill(void) {
  GList *old = gtk_container_get_children(GTK_CONTAINER(lang_box));
  for (GList *l = old; l; l = l->next) gtk_widget_destroy(l->data);
  g_list_free(old);
  for (guint i = 0; i < kb_langs->len; i++) {
    char **f = g_strsplit(kb_langs->pdata[i], "\t", 2);
    const char *lay = f[0] ? f[0] : "us", *var = f[0] && f[1] ? f[1] : "";
    GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *lc = narrow_combo(), *vc = narrow_combo();
    for (guint j = 0; j < xkb_l->len; j++) { Xkb *x = xkb_l->pdata[j]; gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(lc), x->id, x->name); }
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(lc), lay)) { gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(lc), lay, lay); gtk_combo_box_set_active_id(GTK_COMBO_BOX(lc), lay); }
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(vc), "", "Standard");
    for (guint j = 0; j < xkb_v->len; j++) { Xkb *x = xkb_v->pdata[j]; if (!strcmp(x->layout, lay)) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(vc), x->id, x->name); }
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(vc), var)) { gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(vc), var, var); gtk_combo_box_set_active_id(GTK_COMBO_BOX(vc), var); }
    g_signal_connect(lc, "changed", G_CALLBACK(lang_layout), GUINT_TO_POINTER(i));
    g_signal_connect(vc, "changed", G_CALLBACK(lang_variant), GUINT_TO_POINTER(i));
    gtk_box_pack_start(GTK_BOX(h), lc, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), vc, FALSE, FALSE, 0);
    GtkWidget *x = ui_small_button("✕", "Remove", G_CALLBACK(lang_del), GUINT_TO_POINTER(i));
    gtk_widget_set_sensitive(x, kb_langs->len > 1);
    gtk_box_pack_start(GTK_BOX(h), x, FALSE, FALSE, 0);
    ui_row(lang_box, i ? "Also" : "Main", NULL, h);
    g_strfreev(f);
  }
  if (kb_langs->len < 4) { /* xkb admite hasta 4 */
    GtkWidget *a = ui_small_button("Add language", NULL, G_CALLBACK(lang_add), NULL);
    gtk_widget_set_halign(a, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(lang_box), a, FALSE, FALSE, 2);
  }
  gtk_widget_show_all(lang_box);
}
void languages(GtkWidget *box, const char *layouts, const char *variants) {
  xkb_load();
  char *l = cfg_str("keyboard", "layouts", layouts), *v = cfg_str("keyboard", "variants", variants);
  char **ls = g_strsplit(l, ",", -1), **vs = g_strsplit(v, ",", -1);
  guint nv = g_strv_length(vs);
  kb_langs = g_ptr_array_new_with_free_func(g_free);
  for (guint i = 0; ls[i] && i < 4; i++)
    if (*g_strstrip(ls[i])) g_ptr_array_add(kb_langs, g_strdup_printf("%s\t%s", ls[i], i < nv ? g_strstrip(vs[i]) : ""));
  if (!kb_langs->len) g_ptr_array_add(kb_langs, g_strdup("us\t"));
  g_strfreev(ls); g_strfreev(vs); g_free(l); g_free(v);
  lang_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_box_pack_start(GTK_BOX(box), lang_box, FALSE, FALSE, 0);
  lang_fill();
}
