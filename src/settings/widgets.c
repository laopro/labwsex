/* settings/widgets.c: filas de Settings: ui_switch, ui_combo, ui_spin, ui_slider, ui_button */
#include "settings/settings.h"

void on_switch(GObject *o, GParamSpec *p, Key *k) {
  g_key_file_set_string(cfg_file, k->group, k->key, gtk_switch_get_active(GTK_SWITCH(o)) ? "true" : "false");
  cfg_changed(k->apply);
}
static void on_spin(GtkSpinButton *s, Key *k) {
  g_key_file_set_integer(cfg_file, k->group, k->key, gtk_spin_button_get_value_as_int(s));
  cfg_changed(k->apply);
}
static void on_combo(GtkComboBox *c, Key *k) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (id) { g_key_file_set_string(cfg_file, k->group, k->key, id); cfg_changed(k->apply); }
}
static void on_scale(GtkRange *r, Key *k) {
  char b[16];
  g_ascii_formatd(b, sizeof b, "%.2f", gtk_range_get_value(r));
  g_key_file_set_string(cfg_file, k->group, k->key, b);
  cfg_changed(k->apply);
}
char *color_hex(const GdkRGBA *c) { return g_strdup_printf("#%02x%02x%02x", (int)(c->red * 255 + .5), (int)(c->green * 255 + .5), (int)(c->blue * 255 + .5)); }
void on_color(GtkColorButton *b, Key *k) {
  GdkRGBA c;
  gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(b), &c);
  char *s = color_hex(&c);
  g_key_file_set_string(cfg_file, k->group, k->key, s);
  g_free(s);
  cfg_changed(k->apply);
}
GtkWidget *ui_page(GtkStack *stack, const char *name, const char *title, void (*build)(GtkWidget *)) {
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
  gtk_widget_set_margin_top(box, 18); gtk_widget_set_margin_bottom(box, 18);
  GtkWidget *h = gtk_label_new(title);
  gtk_style_context_add_class(gtk_widget_get_style_context(h), "title");
  gtk_label_set_xalign(GTK_LABEL(h), 0);
  gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 4);
  GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  gtk_container_add(GTK_CONTAINER(sc), box);
  g_object_set_data(G_OBJECT(sc), "box", box);
  g_object_set_data(G_OBJECT(sc), "build", build);
  g_object_set_data(G_OBJECT(box), "rebuild", build);
  gtk_stack_add_titled(stack, sc, name, name);
  return box;
}
void build_visible(GtkStack *st) {
  GtkWidget *sc = gtk_stack_get_visible_child(st);
  void (*build)(GtkWidget *) = sc ? g_object_get_data(G_OBJECT(sc), "build") : NULL;
  if (!build) return;
  g_object_set_data(G_OBJECT(sc), "build", NULL);
  GtkWidget *box = g_object_get_data(G_OBJECT(sc), "box");
  build(box);
  gtk_widget_show_all(sc);
}
void on_page(GObject *o, GParamSpec *ps, gpointer u) { build_visible(GTK_STACK(o)); }
void ui_section(GtkWidget *box, const char *t) {
  GtkWidget *l = gtk_label_new(t);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "section");
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
}
GtkWidget *ui_row(GtkWidget *box, const char *title, const char *sub, GtkWidget *w) {
  GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *t = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_style_context_add_class(gtk_widget_get_style_context(r), "row");
  GtkWidget *l = gtk_label_new(title);
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
  gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
  gtk_box_pack_start(GTK_BOX(t), l, FALSE, FALSE, 0);
  if (sub) {
    GtkWidget *s = gtk_label_new(sub);
    gtk_label_set_xalign(GTK_LABEL(s), 0);
    gtk_label_set_line_wrap(GTK_LABEL(s), TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(s), "dim");
    gtk_box_pack_start(GTK_BOX(t), s, FALSE, FALSE, 0);
  }
  gtk_box_pack_start(GTK_BOX(r), t, TRUE, TRUE, 0);
  gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
  gtk_box_pack_end(GTK_BOX(r), w, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(box), r, FALSE, FALSE, 0);
  return r;
}
void ui_slider(GtkWidget *b, const char *title, const char *sub, const char *g, const char *k, char *def, double lo, double hi, double step) {
  GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, lo, hi, step);
  gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
  gtk_widget_set_size_request(sc, 220, -1);
  char *v = cfg_str(g, k, def);
  gtk_range_set_value(GTK_RANGE(sc), g_ascii_strtod(v, NULL));
  g_free(v); g_free(def);
  g_signal_connect(sc, "value-changed", G_CALLBACK(on_scale), cfg_key(g, k, TRUE));
  ui_row(b, title, sub, sc);
}
void onoff_set(GObject *o, GParamSpec *p, GtkLabel *l) { gtk_label_set_text(l, gtk_switch_get_active(GTK_SWITCH(o)) ? "On" : "Off"); }
GtkWidget *ui_switch(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, gboolean def, gboolean apply) {
  GtkWidget *s = gtk_switch_new();
  gtk_switch_set_active(GTK_SWITCH(s), cfg_bool(g, k, def));
  g_signal_connect(s, "notify::active", G_CALLBACK(on_switch), cfg_key(g, k, apply));
  /* como Windows 10: "On"/"Off" junto al interruptor */
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *l = gtk_label_new(NULL);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "onoff");
  gtk_label_set_width_chars(GTK_LABEL(l), 3);
  gtk_label_set_xalign(GTK_LABEL(l), 1);
  onoff_set(G_OBJECT(s), NULL, GTK_LABEL(l));
  g_signal_connect(s, "notify::active", G_CALLBACK(onoff_set), l);
  gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), s, FALSE, FALSE, 0);
  ui_row(box, title, sub, h);
  return s;
}
static void on_entry(GtkEntry *e, Key *k) {
  g_key_file_set_string(cfg_file, k->group, k->key, gtk_entry_get_text(e));
  cfg_changed(k->apply);
}
GtkWidget *ui_entry(const char *g, const char *k, const char *def, const char *empty, int width) { /* guardado vacio es vacio, no def */
  GtkWidget *e = gtk_entry_new();
  char *v = g_key_file_get_string(cfg_file, g, k, NULL);
  gtk_entry_set_text(GTK_ENTRY(e), v ? v : def);
  g_free(v);
  gtk_entry_set_placeholder_text(GTK_ENTRY(e), empty);
  gtk_entry_set_width_chars(GTK_ENTRY(e), width);
  g_signal_connect(e, "changed", G_CALLBACK(on_entry), cfg_key(g, k, FALSE));
  return e;
}
GtkWidget *ui_spin(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, int def, int lo, int hi, gboolean apply) {
  GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, 1);
  gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), cfg_int(g, k, def));
  g_signal_connect(s, "value-changed", G_CALLBACK(on_spin), cfg_key(g, k, apply));
  ui_row(box, title, sub, s);
  return s;
}
/* deja elegido id; si no es una de las opciones (valor propio) se agrega */
void combo_show(GtkWidget *c, const char *id) {
  if (gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), id)) return;
  gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), id, id);
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), id);
}
/* opciones: "id", "texto", ..., NULL (con id "" no sale) */
GtkWidget *ui_combo(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, const char *def, gboolean apply, ...) {
  GtkWidget *c = gtk_combo_box_text_new();
  va_list ap;
  va_start(ap, apply);
  const char *id, *text;
  while ((id = va_arg(ap, const char *))) {
    text = va_arg(ap, const char *);
    if (*id) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), id, text);
  }
  va_end(ap);
  char *cur = cfg_str(g, k, def);
  combo_show(c, cur);
  g_free(cur);
  g_signal_connect(c, "changed", G_CALLBACK(on_combo), cfg_key(g, k, apply));
  ui_row(box, title, sub, c);
  return c;
}
/* temas de iconos y de cursor instalados */
GtkWidget *ui_theme_combo(GtkWidget *box, const char *title, const char *g, const char *k, const char *def, gboolean cursors) {
  GtkWidget *c = gtk_combo_box_text_new();
  GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  char *dirs[] = {g_build_filename(g_get_home_dir(), ".icons", NULL), g_build_filename(g_get_user_data_dir(), "icons", NULL),
                  g_strdup("/usr/local/share/icons"), g_strdup("/usr/share/icons"), NULL};
  GList *names = NULL;
  for (int i = 0; dirs[i]; i++) {
    GDir *d = g_dir_open(dirs[i], 0, NULL);
    const char *n;
    while (d && (n = g_dir_read_name(d))) {
      char *cur = g_build_filename(dirs[i], n, "cursors", NULL), *idx = g_build_filename(dirs[i], n, "index.theme", NULL);
      gboolean has_cur = g_file_test(cur, G_FILE_TEST_IS_DIR), ok = cursors ? has_cur : FALSE;
      if (!cursors && g_file_test(idx, G_FILE_TEST_EXISTS)) { /* tema de iconos: index.theme con carpetas de iconos */
        char *s = NULL;
        g_file_get_contents(idx, &s, NULL, NULL);
        ok = s && strstr(s, "Directories=") && strcmp(n, "default") && strcmp(n, "hicolor") && strcmp(n, "locolor") && !strstr(s, "Name=labwsex title bar");
        g_free(s);
      }
      if (ok && !g_hash_table_contains(seen, n)) {
        g_hash_table_add(seen, g_strdup(n));
        names = g_list_insert_sorted(names, g_strdup(n), (GCompareFunc)g_ascii_strcasecmp);
      }
      g_free(cur); g_free(idx);
    }
    if (d) g_dir_close(d);
    g_free(dirs[i]);
  }
  for (GList *l = names; l; l = l->next) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), l->data, l->data);
  g_list_free_full(names, g_free);
  g_hash_table_unref(seen);
  char *v = cfg_str(g, k, def);
  combo_show(c, v);
  g_free(v);
  g_signal_connect(c, "changed", G_CALLBACK(on_combo), cfg_key(g, k, TRUE));
  ui_row(box, title, NULL, c);
  return c;
}

void run_sh(const char *cmd) {
  char **v = NULL;
  if (g_shell_parse_argv(cmd, NULL, &v, NULL)) g_spawn_async(NULL, v, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
  g_strfreev(v);
}
GtkWidget *ui_button(GtkWidget *box, const char *title, const char *sub, const char *label, GCallback cb) {
  GtkWidget *b = gtk_button_new_with_label(label);
  g_signal_connect(b, "clicked", cb, NULL);
  ui_row(box, title, sub, b);
  return b;
}
/* igual, pero cb recibe solo data (page_refresh, run_sh...) */
void ui_action(GtkWidget *box, const char *title, const char *sub, const char *label, GCallback cb, gpointer data) {
  GtkWidget *b = gtk_button_new_with_label(label);
  g_signal_connect_swapped(b, "clicked", cb, data);
  ui_row(box, title, sub, b);
}
int ui_message(GtkMessageType type, GtkButtonsType buttons, const char *text, const char *sub) { /* aviso o pregunta; devuelve lo elegido */
  GtkWidget *d = gtk_message_dialog_new(main_win ? GTK_WINDOW(main_win) : NULL, GTK_DIALOG_MODAL, type, buttons, "%s", text);
  if (sub) gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", sub);
  int r = gtk_dialog_run(GTK_DIALOG(d));
  gtk_widget_destroy(d);
  return r;
}
void open_uri(GtkWidget *button, gpointer uri) {
  g_autoptr(GError) error = NULL;
  if (gtk_show_uri_on_window(GTK_WINDOW(main_win), uri, GDK_CURRENT_TIME, &error)) return;
  ui_message(GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, error->message, NULL);
}
GtkWidget *ui_hbox(GtkWidget *a, GtkWidget *b) {
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  if (a) gtk_box_pack_start(GTK_BOX(h), a, FALSE, FALSE, 0);
  if (b) gtk_box_pack_start(GTK_BOX(h), b, FALSE, FALSE, 0);
  return h;
}
void ui_text_row(GtkWidget *box, const char *t) {
  GtkWidget *l = gtk_label_new(t);
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim");
  gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 4);
}
