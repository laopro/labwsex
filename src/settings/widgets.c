/* settings/widgets.c: filas de Settings: ui_switch, ui_combo, ui_spin, ui_slider, ui_button */
#include "settings/settings.h"

void on_switch(GObject *o, GParamSpec *p, Key *k) {
  cfg_set(k->group, k->key, gtk_switch_get_active(GTK_SWITCH(o)) ? "true" : "false", k->apply);
}
static void on_spin(GtkSpinButton *s, Key *k) {
  cfg_set_int(k->group, k->key, gtk_spin_button_get_value_as_int(s));
}
static void on_combo(GtkComboBox *c, Key *k) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (id) cfg_set(k->group, k->key, id, k->apply);
}
static void on_scale(GtkRange *r, Key *k) {
  char b[16];
  g_ascii_formatd(b, sizeof b, "%.2f", gtk_range_get_value(r));
  cfg_set(k->group, k->key, b, k->apply);
}
char *color_hex(const GdkRGBA *c) { return g_strdup_printf("#%02x%02x%02x", (int)(c->red * 255 + .5), (int)(c->green * 255 + .5), (int)(c->blue * 255 + .5)); }
void on_color(GtkColorButton *b, Key *k) {
  GdkRGBA c;
  gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(b), &c);
  char *s = color_hex(&c);
  cfg_set(k->group, k->key, s, k->apply);
  g_free(s);
}
void ui_section(GtkWidget *box, const char *t) {
  GtkWidget *l = gtk_label_new(t);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "section");
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
}
static GtkWidget *wrapped(const char *text) {
  GtkWidget *l = gtk_label_new(text);
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
  gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
  return l;
}
/* como Windows 10: el nombre, debajo su control pegado a la izquierda y al final la explicacion en gris */
void ui_row(GtkWidget *box, const char *title, const char *sub, GtkWidget *w) {
  GtkWidget *r = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_style_context_add_class(gtk_widget_get_style_context(r), "row");
  gtk_box_pack_start(GTK_BOX(r), wrapped(title), FALSE, FALSE, 0);
  gtk_widget_set_halign(w, GTK_ALIGN_START);
  if (GTK_IS_COMBO_BOX(w)) gtk_widget_set_size_request(w, 280, -1);
  gtk_box_pack_start(GTK_BOX(r), w, FALSE, FALSE, 0);
  if (sub) ui_text_row(r, sub);
  gtk_box_pack_start(GTK_BOX(box), r, FALSE, FALSE, 0);
}
/* un elemento de una lista (redes, aparatos, atajos, apps): el nombre a la izquierda y lo que se le hace a la derecha */
void ui_item(GtkWidget *box, const char *title, const char *sub, GtkWidget *w) {
  GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *t = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_style_context_add_class(gtk_widget_get_style_context(r), "row");
  gtk_box_pack_start(GTK_BOX(t), wrapped(title), FALSE, FALSE, 0);
  if (sub) ui_text_row(t, sub);
  gtk_widget_set_valign(t, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(r), t, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(r), w, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(box), r, FALSE, FALSE, 0);
}
void ui_slider(GtkWidget *b, const char *title, const char *sub, const char *g, const char *k, char *def, double lo, double hi, double step) {
  GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, lo, hi, step);
  gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
  gtk_widget_set_size_request(sc, 280, -1);
  char *v = cfg_str(g, k, def);
  gtk_range_set_value(GTK_RANGE(sc), g_ascii_strtod(v, NULL));
  g_free(v); g_free(def);
  g_signal_connect(sc, "value-changed", G_CALLBACK(on_scale), cfg_key(g, k, TRUE));
  ui_row(b, title, sub, sc);
}
static void onoff_set(GObject *o, GParamSpec *p, GtkLabel *l) { gtk_label_set_text(l, gtk_switch_get_active(GTK_SWITCH(o)) ? "On" : "Off"); }
GtkWidget *ui_onoff(GtkWidget *s) { /* como Windows 10: "On"/"Off" junto al interruptor */
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *l = gtk_label_new(NULL);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "onoff");
  onoff_set(G_OBJECT(s), NULL, GTK_LABEL(l));
  g_signal_connect(s, "notify::active", G_CALLBACK(onoff_set), l);
  gtk_widget_set_valign(s, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(h), s, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
  return h;
}
GtkWidget *ui_switch(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, gboolean def, gboolean apply) {
  GtkWidget *s = gtk_switch_new();
  gtk_switch_set_active(GTK_SWITCH(s), cfg_bool(g, k, def));
  g_signal_connect(s, "notify::active", G_CALLBACK(on_switch), cfg_key(g, k, apply));
  ui_row(box, title, sub, ui_onoff(s));
  return s;
}
static void on_entry(GtkEntry *e, Key *k) {
  cfg_set(k->group, k->key, gtk_entry_get_text(e), k->apply);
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
void ui_spin(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, int def, int lo, int hi) {
  GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, 1);
  gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), cfg_int(g, k, def));
  g_signal_connect(s, "value-changed", G_CALLBACK(on_spin), cfg_key(g, k, FALSE));
  ui_row(box, title, sub, s);
}
/* deja elegido id; si no es una de las opciones (valor propio) se agrega */
void combo_show(GtkWidget *c, const char *id) {
  if (gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), id)) return;
  gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), id, id);
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), id);
}
/* opciones: "id", "texto", ..., NULL (con id "" no sale) */
void ui_combo(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, const char *def, gboolean apply, ...) {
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
}
/* temas de iconos y de cursor instalados */
void ui_theme_combo(GtkWidget *box, const char *title, const char *g, const char *k, const char *def, gboolean cursors) {
  GtkWidget *c = gtk_combo_box_text_new();
  GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  char *dirs[] = {g_build_filename(g_get_home_dir(), ".icons", NULL), g_build_filename(g_get_user_data_dir(), "icons", NULL),
                  g_strdup("/usr/local/share/icons"), g_strdup("/usr/share/icons"), NULL};
  GList *names = NULL;
  for (int i = 0; dirs[i]; i++) {
    GDir *d = g_dir_open(dirs[i], 0, NULL);
    const char *n;
    while (d && (n = g_dir_read_name(d))) {
      g_autofree char *path = g_build_filename(dirs[i], n, cursors ? "cursors" : "index.theme", NULL);
      gboolean ok = g_file_test(path, cursors ? G_FILE_TEST_IS_DIR : G_FILE_TEST_EXISTS);
      if (ok && !cursors) { /* tema de iconos: index.theme con carpetas de iconos */
        g_autofree char *s = NULL;
        g_file_get_contents(path, &s, NULL, NULL);
        ok = s && strstr(s, "Directories=") && strcmp(n, "default") && strcmp(n, "hicolor") && strcmp(n, "locolor") && !strstr(s, "Name=labwsex title bar");
      }
      if (ok && !g_hash_table_contains(seen, n)) {
        char *name = g_strdup(n);
        g_hash_table_add(seen, name);
        names = g_list_insert_sorted(names, name, (GCompareFunc)g_ascii_strcasecmp);
      }
    }
    if (d) g_dir_close(d);
    g_free(dirs[i]);
  }
  for (GList *l = names; l; l = l->next) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), l->data, l->data);
  g_list_free(names);
  g_hash_table_unref(seen);
  char *v = cfg_str(g, k, def);
  combo_show(c, v);
  g_free(v);
  g_signal_connect(c, "changed", G_CALLBACK(on_combo), cfg_key(g, k, TRUE));
  ui_row(box, title, NULL, c);
}

void run_sh(const char *cmd) {
  g_spawn_command_line_async(cmd, NULL);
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
  gtk_box_pack_start(GTK_BOX(h), a, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), b, FALSE, FALSE, 0);
  return h;
}
void ui_text_row(GtkWidget *box, const char *t) {
  GtkWidget *l = gtk_label_new(t);
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim");
  gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
}
