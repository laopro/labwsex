#define _GNU_SOURCE
#include <fcntl.h>
/* labwc-settings: ajustes graficos del escritorio. Solo existe mientras esta abierto.
 * Guarda en ~/.config/labwc/settings.ini; la barra lo relee sola y "apply" ajusta labwc y GTK. */
#include <gtk/gtk.h>
#include <gio/gdesktopappinfo.h>
#include <json-glib/json-glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include "vendor/nanosvg.h"
#include "vendor/nanosvgrast.h"

static GKeyFile *kf;
static char *ini_path, *cfg;
static guint save_id;
static gboolean need_apply;

/* ---------- guardar ---------- */
static gboolean do_save(gpointer u) {
  save_id = 0;
  char *old = NULL, *bak = g_strconcat(ini_path, ".bak", NULL); /* respaldo: la version anterior queda en settings.ini.bak */
  if (g_file_get_contents(ini_path, &old, NULL, NULL) && *old)
    g_file_set_contents_full(bak, old, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
  g_free(old); g_free(bak);
  g_autofree char *data = g_key_file_to_data(kf, NULL, NULL);
  g_autoptr(GError) error = NULL;
  if (!g_file_set_contents_full(ini_path, data, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error)) {
    GtkWidget *msg = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
                                            "Could not save settings: %s", error->message);
    gtk_dialog_run(GTK_DIALOG(msg));
    gtk_widget_destroy(msg);
    return G_SOURCE_REMOVE;
  }
  if (need_apply) {
    char *a = g_build_filename(cfg, "apply", NULL);
    char *v[] = {a, NULL};
    g_spawn_async(NULL, v, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
    g_free(a);
    need_apply = FALSE;
  }
  return G_SOURCE_REMOVE;
}
static void changed(gboolean apply) {
  need_apply |= apply;
  if (save_id) g_source_remove(save_id);
  save_id = g_timeout_add(350, do_save, NULL);
}
static char *sget(const char *g, const char *k, const char *def) {
  char *v = g_key_file_get_string(kf, g, k, NULL);
  if (v && *v) return v;
  g_free(v);
  return g_strdup(def);
}
static gboolean bget(const char *g, const char *k, gboolean def) {
  char *v = g_key_file_get_string(kf, g, k, NULL);
  gboolean r = def;
  if (v && (!g_ascii_strcasecmp(v, "true") || !g_ascii_strcasecmp(v, "yes") || !strcmp(v, "1"))) r = TRUE;
  if (v && (!g_ascii_strcasecmp(v, "false") || !g_ascii_strcasecmp(v, "no") || !strcmp(v, "0"))) r = FALSE;
  g_free(v);
  return r;
}
static int iget(const char *g, const char *k, int def) {
  char *v = g_key_file_get_string(kf, g, k, NULL);
  gint64 parsed;
  int r = v && g_ascii_string_to_signed(v, 10, G_MININT, G_MAXINT, &parsed, NULL) ? (int)parsed : def;
  g_free(v);
  return r;
}

/* cada control sabe su grupo, clave y si hace falta "apply" */
typedef struct { const char *group, *key; gboolean apply; } Key;
static Key *key(const char *g, const char *k, gboolean apply) {
  Key *x = g_new(Key, 1);
  x->group = g; x->key = k; x->apply = apply;
  return x;
}
static void on_switch(GObject *o, GParamSpec *p, Key *k) {
  g_key_file_set_string(kf, k->group, k->key, gtk_switch_get_active(GTK_SWITCH(o)) ? "true" : "false");
  changed(k->apply);
}
static void on_spin(GtkSpinButton *s, Key *k) {
  g_key_file_set_integer(kf, k->group, k->key, gtk_spin_button_get_value_as_int(s));
  changed(k->apply);
}
static void on_combo(GtkComboBox *c, Key *k) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (id) { g_key_file_set_string(kf, k->group, k->key, id); changed(k->apply); }
}
static void on_scale(GtkRange *r, Key *k) {
  char b[16];
  g_ascii_formatd(b, sizeof b, "%.2f", gtk_range_get_value(r));
  g_key_file_set_string(kf, k->group, k->key, b);
  changed(k->apply);
}
static void on_color(GtkColorButton *b, Key *k) {
  GdkRGBA c;
  gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(b), &c);
  char *s = g_strdup_printf("#%02x%02x%02x", (int)(c.red * 255 + .5), (int)(c.green * 255 + .5), (int)(c.blue * 255 + .5));
  g_key_file_set_string(kf, k->group, k->key, s);
  g_free(s);
  changed(k->apply);
}

/* ---------- construccion ---------- */
/* cada pagina se arma la primera vez que se ve: abrir Settings es rapido y usa menos memoria */
static GtkWidget *main_win;
static GtkWidget *page(GtkStack *stack, const char *name, const char *title, void (*build)(GtkWidget *)) {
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
static void build_visible(GtkStack *st) {
  GtkWidget *sc = gtk_stack_get_visible_child(st);
  void (*build)(GtkWidget *) = sc ? g_object_get_data(G_OBJECT(sc), "build") : NULL;
  if (!build) return;
  g_object_set_data(G_OBJECT(sc), "build", NULL);
  GtkWidget *box = g_object_get_data(G_OBJECT(sc), "box");
  build(box);
  gtk_widget_show_all(sc);
}
static void on_page(GObject *o, GParamSpec *ps, gpointer u) { build_visible(GTK_STACK(o)); }
static void section(GtkWidget *box, const char *t) {
  GtkWidget *l = gtk_label_new(t);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "section");
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
}
static GtkWidget *row(GtkWidget *box, const char *title, const char *sub, GtkWidget *w) {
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
static void slider(GtkWidget *b, const char *title, const char *sub, const char *g, const char *k, char *def, double lo, double hi, double step) {
  GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, lo, hi, step);
  gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
  gtk_widget_set_size_request(sc, 220, -1);
  char *v = sget(g, k, def);
  gtk_range_set_value(GTK_RANGE(sc), g_ascii_strtod(v, NULL));
  g_free(v); g_free(def);
  g_signal_connect(sc, "value-changed", G_CALLBACK(on_scale), key(g, k, TRUE));
  row(b, title, sub, sc);
}
static void onoff_set(GObject *o, GParamSpec *p, GtkLabel *l) { gtk_label_set_text(l, gtk_switch_get_active(GTK_SWITCH(o)) ? "On" : "Off"); }
static GtkWidget *sw(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, gboolean def, gboolean apply) {
  GtkWidget *s = gtk_switch_new();
  gtk_switch_set_active(GTK_SWITCH(s), bget(g, k, def));
  g_signal_connect(s, "notify::active", G_CALLBACK(on_switch), key(g, k, apply));
  /* como Windows 10: "On"/"Off" junto al interruptor */
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *l = gtk_label_new(NULL);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "onoff");
  gtk_label_set_width_chars(GTK_LABEL(l), 3);
  gtk_label_set_xalign(GTK_LABEL(l), 1);
  onoff_set(G_OBJECT(s), NULL, GTK_LABEL(l));
  g_signal_connect(s, "notify::active", G_CALLBACK(onoff_set), l);
  gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), s, FALSE, FALSE, 0);
  row(box, title, sub, h);
  return s;
}
static GtkWidget *spin(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, int def, int lo, int hi, gboolean apply) {
  GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, 1);
  gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), iget(g, k, def));
  g_signal_connect(s, "value-changed", G_CALLBACK(on_spin), key(g, k, apply));
  row(box, title, sub, s);
  return s;
}
/* opciones: "id", "texto", ..., NULL */
static GtkWidget *combo(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, const char *def, gboolean apply, ...) {
  GtkWidget *c = gtk_combo_box_text_new();
  va_list ap;
  va_start(ap, apply);
  const char *id;
  while ((id = va_arg(ap, const char *))) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), id, va_arg(ap, const char *));
  va_end(ap);
  char *cur = sget(g, k, def);
  if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur)) { /* valor propio: mostrarlo igual */
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), cur, cur);
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur);
  }
  g_free(cur);
  g_signal_connect(c, "changed", G_CALLBACK(on_combo), key(g, k, apply));
  row(box, title, sub, c);
  return c;
}
/* temas de iconos y de cursor instalados */
static GtkWidget *theme_combo(GtkWidget *box, const char *title, const char *g, const char *k, const char *def, gboolean cursors) {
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
        ok = s && strstr(s, "Directories=") && strcmp(n, "default") && strcmp(n, "hicolor") && strcmp(n, "locolor");
        g_free(s);
      }
      if (ok && !g_hash_table_contains(seen, n)) { g_hash_table_add(seen, g_strdup(n)); names = g_list_insert_sorted(names, g_strdup(n), (GCompareFunc)g_ascii_strcasecmp); }
      g_free(cur); g_free(idx);
    }
    if (d) g_dir_close(d);
    g_free(dirs[i]);
  }
  for (GList *l = names; l; l = l->next) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), l->data, l->data);
  g_list_free_full(names, g_free);
  g_hash_table_unref(seen);
  char *v = sget(g, k, def);
  if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), v)) { gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), v, v); gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), v); }
  g_free(v);
  g_signal_connect(c, "changed", G_CALLBACK(on_combo), key(g, k, TRUE));
  row(box, title, NULL, c);
  return c;
}

static GtkWidget *button(GtkWidget *box, const char *title, const char *sub, const char *label, GCallback cb);
#include "keyboard.h"

static void run(const char *cmd) {
  char **v = NULL;
  if (g_shell_parse_argv(cmd, NULL, &v, NULL)) g_spawn_async(NULL, v, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
  g_strfreev(v);
}
/* ---------- fondo ---------- */
/* file: "wallpaper" o "lockscreen" (este ademas puede volver a usar el fondo del escritorio) */
static void picture_dialog(const char *file) {
  gboolean lockscr = !strcmp(file, "lockscreen");
  GtkWidget *d = gtk_file_chooser_dialog_new(lockscr ? "Choose lock screen background" : "Choose wallpaper", NULL, GTK_FILE_CHOOSER_ACTION_OPEN,
                                             "Solid color...", 1, "Cancel", GTK_RESPONSE_CANCEL, lockscr ? "Use this picture" : "Set as wallpaper",
                                             GTK_RESPONSE_ACCEPT, NULL);
  if (lockscr) gtk_dialog_add_button(GTK_DIALOG(d), "Same as desktop", 2);
  GtkFileFilter *f = gtk_file_filter_new();
  gtk_file_filter_set_name(f, "Pictures"); /* los que sabe leer labwc-shell */
  for (const char *const *e = (const char *const[]){"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.gif", "*.PNG", "*.JPG", "*.JPEG", NULL}; *e; e++) gtk_file_filter_add_pattern(f, *e);
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
  const char *pics = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
  if (pics) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), pics);
  gtk_file_chooser_add_shortcut_folder(GTK_FILE_CHOOSER(d), "/usr/share/wallpapers", NULL);
  gtk_window_set_default_size(GTK_WINDOW(d), 800, 520);
  int r = gtk_dialog_run(GTK_DIALOG(d));
  char *cfg = g_build_filename(g_get_user_config_dir(), "labwc", file, NULL);
  if (r == 2) g_file_set_contents(cfg, "desktop", -1, NULL);
  if (r == 1) { /* color liso: casi no gasta memoria */
    gtk_widget_hide(d);
    GtkWidget *c = gtk_color_chooser_dialog_new("Wallpaper color", NULL);
    gtk_color_chooser_set_use_alpha(GTK_COLOR_CHOOSER(c), FALSE);
    if (gtk_dialog_run(GTK_DIALOG(c)) == GTK_RESPONSE_OK) {
      GdkRGBA rgba; gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(c), &rgba);
      char *v = g_strdup_printf("#%02x%02x%02x", (int)(rgba.red * 255 + .5), (int)(rgba.green * 255 + .5), (int)(rgba.blue * 255 + .5));
      g_file_set_contents(cfg, v, -1, NULL); g_free(v);
    }
    gtk_widget_destroy(c);
  }
  if (r == GTK_RESPONSE_ACCEPT) {
    char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
    if (path) g_file_set_contents(cfg, path, -1, NULL);
    g_free(path);
  }
  g_free(cfg);
  gtk_widget_destroy(d);
  }

/* ---------- boton de Inicio ---------- */
static void on_start_text(GtkEntry *e, gpointer u) {
  g_key_file_set_string(kf, "bar", "start_text", gtk_entry_get_text(e));
  changed(FALSE);
}
static void on_start_icon(GtkEntry *e, gpointer u) {
  g_key_file_set_string(kf, "bar", "start_icon", gtk_entry_get_text(e));
  changed(FALSE);
}
static void start_icon_browse(GtkButton *b, gpointer entry) {
  GtkWidget *d = gtk_file_chooser_dialog_new("Choose Start button icon", NULL, GTK_FILE_CHOOSER_ACTION_OPEN, "Cancel", GTK_RESPONSE_CANCEL,
                                             "Use this icon", GTK_RESPONSE_ACCEPT, NULL);
  GtkFileFilter *f = gtk_file_filter_new();
  gtk_file_filter_set_name(f, "Pictures");
  for (const char *const *e = (const char *const[]){"*.svg", "*.png", "*.jpg", "*.jpeg", "*.SVG", "*.PNG", NULL}; *e; e++) gtk_file_filter_add_pattern(f, *e);
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
  gtk_file_chooser_add_shortcut_folder(GTK_FILE_CHOOSER(d), "/usr/share/icons", NULL);
  gtk_window_set_default_size(GTK_WINDOW(d), 800, 520);
  if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
    char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
    if (path) gtk_entry_set_text(GTK_ENTRY(entry), path);
    g_free(path);
  }
  gtk_widget_destroy(d);
}
static void start_button(GtkWidget *b) {
  GtkWidget *t = gtk_entry_new();
  char *v = g_key_file_get_string(kf, "bar", "start_text", NULL); /* vacio = sin texto */
  gtk_entry_set_text(GTK_ENTRY(t), v ? v : "Start");
  g_free(v);
  gtk_entry_set_placeholder_text(GTK_ENTRY(t), "No text");
  gtk_entry_set_width_chars(GTK_ENTRY(t), 14);
  g_signal_connect(t, "changed", G_CALLBACK(on_start_text), NULL);
  row(b, "Start button text", "Leave it empty to show only the icon", t);
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *i = gtk_entry_new(), *br = gtk_button_new_with_label("Browse...");
  v = g_key_file_get_string(kf, "bar", "start_icon", NULL);
  gtk_entry_set_text(GTK_ENTRY(i), v ? v : "");
  g_free(v);
  gtk_entry_set_placeholder_text(GTK_ENTRY(i), "No icon");
  gtk_entry_set_width_chars(GTK_ENTRY(i), 18);
  g_signal_connect(i, "changed", G_CALLBACK(on_start_icon), NULL);
  g_signal_connect(br, "clicked", G_CALLBACK(start_icon_browse), i);
  gtk_box_pack_start(GTK_BOX(h), i, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), br, FALSE, FALSE, 0);
  row(b, "Start button icon", "A picture (SVG or PNG) or an icon name, like start-here", h);
}
/* barritas de RAM, CPU y red: el texto de al lado y el interruptor en el mismo renglon */
static void on_entry_text(GtkEntry *e, Key *k) {
  g_key_file_set_string(kf, k->group, k->key, gtk_entry_get_text(e));
  changed(k->apply);
}
static void meter_row(GtkWidget *b, const char *title, const char *k, const char *tk, const char *def) {
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *t = gtk_entry_new(), *s = gtk_switch_new();
  char *v = g_key_file_get_string(kf, "bar", tk, NULL); /* vacio = solo la barrita */
  gtk_entry_set_text(GTK_ENTRY(t), v ? v : def);
  g_free(v);
  gtk_entry_set_placeholder_text(GTK_ENTRY(t), "No text");
  gtk_entry_set_width_chars(GTK_ENTRY(t), 10);
  g_signal_connect(t, "changed", G_CALLBACK(on_entry_text), key("bar", tk, FALSE));
  gtk_switch_set_active(GTK_SWITCH(s), bget("bar", k, FALSE));
  gtk_widget_set_valign(s, GTK_ALIGN_CENTER);
  g_signal_connect(s, "notify::active", G_CALLBACK(on_switch), key("bar", k, FALSE));
  gtk_box_pack_start(GTK_BOX(h), t, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), s, FALSE, FALSE, 0);
  row(b, title, "Text next to the bar", h);
}
static void wallpaper_dialog(void) { picture_dialog("wallpaper"); }
static void wallpaper(GtkButton *b, gpointer u) { wallpaper_dialog(); }
static void on_dim(GtkRange *r, gpointer u) {
  g_key_file_set_integer(kf, "lock", "dim", (int)gtk_range_get_value(r));
  changed(FALSE);
}
/* labwc-settings dim ORIGEN DESTINO PORCENTAJE: copia oscurecida para la pantalla de bloqueo */
static int dim_image(const char *src, const char *dst, int pct) {
  GdkPixbuf *p = gdk_pixbuf_new_from_file(src, NULL);
  if (!p) return 1;
  int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p);
  if (w > 3840) { /* mas grande no se nota y tarda en bloquear */
    GdkPixbuf *s = gdk_pixbuf_scale_simple(p, 3840, (int)((double)h * 3840 / w), GDK_INTERP_BILINEAR);
    g_object_unref(p); p = s;
    if (!p) return 1;
  }
  if (gdk_pixbuf_get_has_alpha(p)) { GdkPixbuf *s = gdk_pixbuf_add_alpha(p, FALSE, 0, 0, 0); g_object_unref(p); p = s; }
  int n = gdk_pixbuf_get_n_channels(p), rs = gdk_pixbuf_get_rowstride(p), k = 100 - CLAMP(pct, 0, 95);
  w = gdk_pixbuf_get_width(p); h = gdk_pixbuf_get_height(p);
  guchar *px = gdk_pixbuf_get_pixels(p);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      guchar *q = px + y * rs + x * n;
      for (int c = 0; c < 3; c++) q[c] = q[c] * k / 100;
    }
  char *tmp = g_strconcat(dst, ".tmp", NULL);
  gboolean ok = gdk_pixbuf_save(p, tmp, "jpeg", NULL, "quality", "92", NULL) && !g_rename(tmp, dst);
  g_unlink(tmp); g_free(tmp);
  g_object_unref(p);
  return !ok;
}
static void lock_bg(GtkButton *b, gpointer u) { picture_dialog("lockscreen"); }
/* ---------- que compartir (OBS, videollamadas) ----------
 * xdg-desktop-portal-wlr manda una linea por pantalla o ventana; se devuelve la elegida tal cual. */
static void share_pick(GtkListBox *l, GtkListBoxRow *r, GtkDialog *d) { gtk_dialog_response(d, gtk_list_box_row_get_index(r) + 1); }
static void share_dialog(void) {
  GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
  char b[1024];
  while (fgets(b, sizeof b, stdin)) {
    b[strcspn(b, "\n")] = 0;
    if (*b) g_ptr_array_add(a, g_strdup(b));
  }
  if (a->len == 1) puts(a->pdata[0]); /* solo hay una opcion: sin preguntar */
  if (a->len < 2) return;
  GtkWidget *d = gtk_dialog_new_with_buttons("Share your screen", NULL, 0, "Cancel", GTK_RESPONSE_CANCEL, NULL);
  GtkWidget *l = gtk_list_box_new(), *sw = gtk_scrolled_window_new(NULL, NULL);
  gtk_list_box_set_selection_mode(GTK_LIST_BOX(l), GTK_SELECTION_NONE);
  for (guint i = 0; i < a->len; i++) {
    const char *s = a->pdata[i];
    gboolean win = g_str_has_prefix(s, "Window: "), mon = g_str_has_prefix(s, "Monitor: ");
    char *name = g_strdup(win ? s + 8 : mon ? s + 9 : s);
    char *p = win ? g_strrstr(name, " (") : NULL; /* el identificador interno no se muestra */
    if (p) *p = 0;
    GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *t = gtk_label_new(name);
    gtk_label_set_xalign(GTK_LABEL(t), 0);
    gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(t), 50);
    gtk_box_pack_start(GTK_BOX(h), gtk_image_new_from_icon_name(win ? "window-new" : "video-display", GTK_ICON_SIZE_DND), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), t, TRUE, TRUE, 0);
    g_object_set(h, "margin", 10, NULL);
    gtk_container_add(GTK_CONTAINER(l), h);
    g_free(name);
  }
  g_signal_connect(l, "row-activated", G_CALLBACK(share_pick), d);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sw), TRUE);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sw), 420);
  gtk_container_add(GTK_CONTAINER(sw), l);
  gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), sw, TRUE, TRUE, 0);
  gtk_window_set_default_size(GTK_WINDOW(d), 460, -1);
  gtk_window_set_position(GTK_WINDOW(d), GTK_WIN_POS_CENTER);
  gtk_widget_show_all(d);
  gtk_widget_grab_focus(GTK_WIDGET(gtk_list_box_get_row_at_index(GTK_LIST_BOX(l), 0)));
  int r = gtk_dialog_run(GTK_DIALOG(d));
  if (r > 0 && r <= (int)a->len) puts(a->pdata[r - 1]);
}

/* ---------- energia: bateria e hibernar ---------- */
static gboolean logind_yes(const char *m) {
  GDBusConnection *c = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
  GVariant *r = c ? g_dbus_connection_call_sync(c, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", m, NULL,
                                                G_VARIANT_TYPE("(s)"), 0, 2000, NULL, NULL) : NULL;
  const char *v = NULL;
  if (r) g_variant_get(r, "(&s)", &v);
  gboolean ok = v && !strcmp(v, "yes");
  if (r) g_variant_unref(r);
  if (c) g_object_unref(c);
  return ok;
}
static gboolean has_battery(void) {
  GDir *d = g_dir_open("/sys/class/power_supply", 0, NULL);
  const char *n;
  gboolean r = FALSE;
  while (d && !r && (n = g_dir_read_name(d))) {
    char *p = g_build_filename("/sys/class/power_supply", n, "type", NULL), *t = NULL, *sp = g_build_filename("/sys/class/power_supply", n, "scope", NULL), *sc = NULL;
    g_file_get_contents(p, &t, NULL, NULL);
    g_file_get_contents(sp, &sc, NULL, NULL);
    r = t && g_str_has_prefix(t, "Battery") && !(sc && g_str_has_prefix(sc, "Device"));
    g_free(p); g_free(t); g_free(sp); g_free(sc);
  }
  if (d) g_dir_close(d);
  return r;
}
/* el tiempo antes de hibernar lo lee el sistema (systemd): se escribe con sudo en una terminal */
static void on_hibernate(GtkComboBox *c, gpointer u) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (!id) return;
  int min = atoi(id);
  g_key_file_set_integer(kf, "power", "hibernate_after", min);
  changed(FALSE);
  char *script = min > 0 ? g_strdup_printf("mkdir -p /etc/systemd/sleep.conf.d /etc/systemd/logind.conf.d && "
                                           "printf '[Sleep]\\nHibernateDelaySec=%dmin\\n' > /etc/systemd/sleep.conf.d/labwc-ligero.conf && "
                                           "printf '[Login]\\nHandleLidSwitch=suspend-then-hibernate\\n' > /etc/systemd/logind.conf.d/labwc-ligero.conf && "
                                           "systemctl kill -s HUP systemd-logind", min)
                         : g_strdup("rm -f /etc/systemd/sleep.conf.d/labwc-ligero.conf /etc/systemd/logind.conf.d/labwc-ligero.conf && "
                                    "systemctl kill -s HUP systemd-logind");
  char *cmd = g_strdup_printf("echo 'Saving the sleep setting for the whole system (asks for your password).'; echo; "
                              "if sudo sh -c \"%s\"; then echo Done.; else echo 'Not saved.'; fi; sleep 2", script);
  const char *v[] = {"foot", "-T", "Sleep settings", "-W", "70x8", "sh", "-c", cmd, NULL};
  g_spawn_async(NULL, (char **)v, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
  g_free(script); g_free(cmd);
}
static void power_page(GtkWidget *b) {
  gboolean hib = logind_yes("CanHibernate");
  section(b, "Power button");
  if (hib)
    combo(b, "When I press the power button", NULL, "power", "button", "menu", FALSE, "menu", "Ask me", "suspend", "Sleep",
          "hibernate", "Hibernate", "poweroff", "Shut down", "lock", "Lock", "nothing", "Do nothing", NULL);
  else
    combo(b, "When I press the power button", NULL, "power", "button", "menu", FALSE, "menu", "Ask me", "suspend", "Sleep",
          "poweroff", "Shut down", "lock", "Lock", "nothing", "Do nothing", NULL);
  if (has_battery()) {
    section(b, "Battery");
    combo(b, "Battery saver", "Lower brightness and power use until you plug in", "battery", "saver", "20", FALSE, "0", "Off", "10", "At 10%",
          "20", "At 20%", "30", "At 30%", "50", "At 50%", NULL);
    combo(b, "Low battery warning", NULL, "battery", "low", "15", FALSE, "0", "Off", "10", "At 10%", "15", "At 15%", "20", "At 20%", "25", "At 25%",
          "30", "At 30%", NULL);
    combo(b, "Critical battery level", NULL, "battery", "critical", "5", FALSE, "0", "Off", "3", "3%", "5", "5%", "7", "7%", "10", "10%", NULL);
    if (hib)
      combo(b, "At critical level", "One minute after the warning, if it's still unplugged", "battery", "critical_action", "suspend", FALSE, "suspend",
            "Sleep", "hibernate", "Hibernate", "poweroff", "Shut down", "none", "Only warn", NULL);
    else
      combo(b, "At critical level", "One minute after the warning, if it's still unplugged", "battery", "critical_action", "suspend", FALSE, "suspend",
            "Sleep", "poweroff", "Shut down", "none", "Only warn", NULL);
  }
  section(b, "Hibernate");
  if (!hib) {
    GtkWidget *l = gtk_label_new("Not available");
    gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim");
    row(b, "Hibernate", "This computer can't hibernate (it needs swap on disk as big as the RAM)", l);
    return;
  }
  GtkWidget *c = gtk_combo_box_text_new();
  const char *opt[][2] = {{"0", "Never"}, {"30", "30 minutes"}, {"60", "1 hour"}, {"120", "2 hours"}, {"180", "3 hours"}, {"360", "6 hours"}};
  for (guint i = 0; i < G_N_ELEMENTS(opt); i++) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), opt[i][0], opt[i][1]);
  char *cur = g_strdup_printf("%d", iget("power", "hibernate_after", 0));
  if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur)) { gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), cur, cur); gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur); }
  g_free(cur);
  g_signal_connect(c, "changed", G_CALLBACK(on_hibernate), NULL);
  row(b, "Hibernate after sleeping for", "Saves everything to disk and turns off, so a sleeping laptop doesn't run out of battery", c);
}

static void update_now(GtkButton *button, gpointer data) {
  char *cmd = g_build_filename(g_get_home_dir(), ".local/bin/labwsex", NULL);
  const char *v[] = {"foot", "-T", "Update", "sh", "-c", "\"$0\" check --interactive; echo; printf 'Press Enter to close'; read x", cmd, NULL};
  g_spawn_async(NULL, (char **)v, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
  g_free(cmd);
}
static GtkWidget *button(GtkWidget *box, const char *title, const char *sub, const char *label, GCallback cb) {
  GtkWidget *b = gtk_button_new_with_label(label);
  g_signal_connect(b, "clicked", cb, NULL);
  row(box, title, sub, b);
  return b;
}

/* ---------- avisos ---------- */
/* ---------- pantallas (wlr-randr; se guarda en ~/.config/labwc/monitors, propio de cada compu) ---------- */
typedef struct {
  char *name, *mode, *old_mode; /* mode: "1920x1080@60.000000" */
  double scale, old_scale;
  GtkWidget *mc, *sc;
  int x, y; /* posicion en el escritorio, en pixeles logicos */
  gboolean turned; /* girada 90 o 270 grados */
} Mon;
static GPtrArray *mons;
static guint revert_id;
static int revert_left;
static GtkWidget *revert_dlg;

static char *mon_cmd(Mon *m, const char *mode, double scale) {
  char s[G_ASCII_DTOSTR_BUF_SIZE];
  g_ascii_formatd(s, sizeof s, "%g", scale);
  return g_strdup_printf("wlr-randr --output %s --mode %s --scale %s", m->name, mode, s);
}
static gboolean mon_set(Mon *m, const char *mode, double scale) {
  char *c = mon_cmd(m, mode, scale);
  int st = -1;
  g_spawn_command_line_sync(c, NULL, NULL, &st, NULL);
  g_free(c);
  return st == 0;
}
/* reescribe la linea de esta pantalla y deja las demas como estaban */
static void mon_save(Mon *m) {
  char *p = g_build_filename(cfg, "monitors", NULL), *old = NULL;
  GString *s = g_string_new("#!/bin/sh\n# Pantallas de esta compu (Settings > Display). La barra aplica cada linea al conectarse esa pantalla.\n");
  char *tag = g_strdup_printf("--output %s ", m->name);
  if (g_file_get_contents(p, &old, NULL, NULL)) {
    char **l = g_strsplit(old, "\n", -1);
    for (char **x = l; *x; x++)
      if (g_str_has_prefix(*x, "wlr-randr ") && !strstr(*x, tag)) g_string_append_printf(s, "%s\n", *x);
    g_strfreev(l);
  }
  char *c = mon_cmd(m, m->mode, m->scale);
  g_string_append_printf(s, "%s\n", c);
  g_file_set_contents(p, s->str, -1, NULL);
  g_free(c); g_free(tag); g_free(old); g_free(p);
  g_string_free(s, TRUE);
}
/* ---------- acomodo: arrastrar las pantallas como en Windows (se guarda en ~/.config/labwc/layouts,
 * una linea por cada combinacion de pantallas; la barra la aplica al conectarlas) ---------- */
static GtkWidget *arr_area;
static Mon *arr_drag;
static double arr_k = 1, arr_ox, arr_oy, arr_px, arr_py;
static int arr_sx, arr_sy;

static void mon_size(Mon *m, int *w, int *h) {
  int a = 1920, b = 1080;
  if (m->mode) sscanf(m->mode, "%dx%d", &a, &b);
  double s = m->scale > 0 ? m->scale : 1;
  *w = (int)((m->turned ? b : a) / s + .5);
  *h = (int)((m->turned ? a : b) / s + .5);
}
static gboolean mon_over(Mon *a, int x, int y, Mon *b) {
  int aw, ah, bw, bh;
  mon_size(a, &aw, &ah); mon_size(b, &bw, &bh);
  return x < b->x + bw && x + aw > b->x && y < b->y + bh && y + ah > b->y;
}
/* pega m al borde mas cercano de alguna de las pantallas fijas: sin huecos ni encimadas,
 * para que el raton siempre pueda pasar */
static void mon_snap(Mon *m, GPtrArray *fixed) {
  int w, h, bx = m->x, by = m->y;
  double best = -1;
  mon_size(m, &w, &h);
  for (guint i = 0; i < fixed->len; i++) {
    Mon *o = fixed->pdata[i];
    int ow, oh;
    mon_size(o, &ow, &oh);
    for (int side = 0; side < 4; side++) { /* izquierda, derecha, arriba, abajo */
      gboolean horiz = side < 2;
      int len = horiz ? h : w, olen = horiz ? oh : ow, o0 = horiz ? o->y : o->x, v = horiz ? m->y : m->x;
      int min = MIN(len, olen) / 5, grab = MIN(len, olen) / 8;
      v = CLAMP(v, o0 - len + min, o0 + olen - min);
      /* iman: alinear arriba, centro o abajo */
      if (ABS(v - o0) < grab) v = o0;
      else if (ABS(v - (o0 + olen - len)) < grab) v = o0 + olen - len;
      else if (ABS(v - (o0 + (olen - len) / 2)) < grab) v = o0 + (olen - len) / 2;
      int x = horiz ? (side == 0 ? o->x - w : o->x + ow) : v;
      int y = horiz ? v : (side == 2 ? o->y - h : o->y + oh);
      gboolean hit = FALSE;
      for (guint j = 0; j < fixed->len; j++) hit |= mon_over(m, x, y, fixed->pdata[j]);
      double d = (double)(x - m->x) * (x - m->x) + (double)(y - m->y) * (y - m->y);
      if (!hit && (best < 0 || d < best)) { best = d; bx = x; by = y; }
    }
  }
  m->x = bx; m->y = by;
}
static gboolean mon_touch(Mon *a, Mon *b) {
  int aw, ah, bw, bh;
  mon_size(a, &aw, &ah); mon_size(b, &bw, &bh);
  gboolean ox = a->x < b->x + bw && b->x < a->x + aw, oy = a->y < b->y + bh && b->y < a->y + ah;
  return ((a->x + aw == b->x || b->x + bw == a->x) && oy) || ((a->y + ah == b->y || b->y + bh == a->y) && ox);
}
/* a partir de "base": las que ya la tocan sin encimarse se quedan, las demas se pegan */
static void mon_arrange(Mon *base) {
  GPtrArray *done = g_ptr_array_new();
  g_ptr_array_add(done, base);
  gboolean more = TRUE;
  while (more) {
    more = FALSE;
    for (guint i = 0; i < mons->len; i++) {
      Mon *m = mons->pdata[i];
      if (g_ptr_array_find(done, m, NULL)) continue;
      gboolean touch = FALSE, hit = FALSE;
      for (guint j = 0; j < done->len; j++) { touch |= mon_touch(m, done->pdata[j]); hit |= mon_over(m, m->x, m->y, done->pdata[j]); }
      if (touch && !hit) { g_ptr_array_add(done, m); more = TRUE; }
    }
    if (more) continue;
    for (guint i = 0; i < mons->len; i++) {
      Mon *m = mons->pdata[i];
      if (g_ptr_array_find(done, m, NULL)) continue;
      mon_snap(m, done);
      g_ptr_array_add(done, m);
      more = TRUE;
      break;
    }
  }
  g_ptr_array_free(done, TRUE);
  int x0 = G_MAXINT, y0 = G_MAXINT;
  for (guint i = 0; i < mons->len; i++) { Mon *m = mons->pdata[i]; x0 = MIN(x0, m->x); y0 = MIN(y0, m->y); }
  for (guint i = 0; i < mons->len; i++) { Mon *m = mons->pdata[i]; m->x -= x0; m->y -= y0; }
}
static gboolean layout_same(const char *line) { /* la linea es de estas mismas pantallas? */
  guint n = 0;
  for (const char *p = line; (p = strstr(p, "--output ")); p += 9) n++;
  if (n != mons->len) return FALSE;
  for (guint i = 0; i < mons->len; i++) {
    char *tag = g_strdup_printf("--output %s ", ((Mon *)mons->pdata[i])->name);
    gboolean in = strstr(line, tag) != NULL;
    g_free(tag);
    if (!in) return FALSE;
  }
  return TRUE;
}
static void layout_apply(void) {
  GString *c = g_string_new("wlr-randr");
  for (guint i = 0; i < mons->len; i++) {
    Mon *m = mons->pdata[i];
    g_string_append_printf(c, " --output %s --pos %d,%d", m->name, m->x, m->y);
  }
  int st = -1;
  g_spawn_command_line_sync(c->str, NULL, NULL, &st, NULL);
  if (st == 0) {
    char *p = g_build_filename(cfg, "layouts", NULL), *old = NULL;
    GString *s = g_string_new("# Acomodo de las pantallas (Settings > Display). Una linea por combinacion.\n");
    if (g_file_get_contents(p, &old, NULL, NULL)) {
      char **l = g_strsplit(old, "\n", -1);
      for (char **x = l; *x; x++)
        if (g_str_has_prefix(*x, "wlr-randr ") && !layout_same(*x)) g_string_append_printf(s, "%s\n", *x);
      g_strfreev(l);
    }
    g_string_append_printf(s, "%s\n", c->str);
    g_file_set_contents(p, s->str, -1, NULL);
    g_free(p); g_free(old);
    g_string_free(s, TRUE);
  }
  g_string_free(c, TRUE);
}
static gboolean arr_draw(GtkWidget *a, cairo_t *cr, gpointer u) {
  int W = gtk_widget_get_allocated_width(a), H = gtk_widget_get_allocated_height(a);
  if (!arr_drag) { /* ajustar la vista; quieta mientras se arrastra */
    int x0 = G_MAXINT, y0 = G_MAXINT, x1 = G_MININT, y1 = G_MININT;
    for (guint i = 0; i < mons->len; i++) {
      Mon *m = mons->pdata[i];
      int w, h;
      mon_size(m, &w, &h);
      x0 = MIN(x0, m->x); y0 = MIN(y0, m->y); x1 = MAX(x1, m->x + w); y1 = MAX(y1, m->y + h);
    }
    arr_k = MIN(W / ((x1 - x0) * 1.6), H / ((y1 - y0) * 1.4));
    arr_ox = (W - (x1 - x0) * arr_k) / 2 - x0 * arr_k;
    arr_oy = (H - (y1 - y0) * arr_k) / 2 - y0 * arr_k;
  }
  cairo_set_source_rgb(cr, .10, .11, .13);
  cairo_paint(cr);
  for (guint i = 0; i < mons->len; i++) {
    Mon *m = mons->pdata[i];
    int w, h;
    mon_size(m, &w, &h);
    double x = arr_ox + m->x * arr_k, y = arr_oy + m->y * arr_k;
    cairo_rectangle(cr, x + 1, y + 1, w * arr_k - 2, h * arr_k - 2);
    if (m == arr_drag) cairo_set_source_rgba(cr, .0, .47, .84, .85);
    else cairo_set_source_rgb(cr, .22, .24, .28);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, .45, .5, .58);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    char *t = g_strdup_printf("%u\n%s\n%d × %d", i + 1, m->name, w, h);
    PangoLayout *l = gtk_widget_create_pango_layout(a, t);
    pango_layout_set_alignment(l, PANGO_ALIGN_CENTER);
    int tw, th;
    pango_layout_get_pixel_size(l, &tw, &th);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_move_to(cr, x + (w * arr_k - tw) / 2, y + (h * arr_k - th) / 2);
    pango_cairo_show_layout(cr, l);
    g_object_unref(l);
    g_free(t);
  }
  return TRUE;
}
static gboolean arr_press(GtkWidget *a, GdkEventButton *e, gpointer u) {
  if (e->button != 1) return TRUE;
  for (guint i = 0; i < mons->len; i++) {
    Mon *m = mons->pdata[i];
    int w, h;
    mon_size(m, &w, &h);
    double x = (e->x - arr_ox) / arr_k, y = (e->y - arr_oy) / arr_k;
    if (x >= m->x && x < m->x + w && y >= m->y && y < m->y + h) {
      arr_drag = m; arr_px = e->x; arr_py = e->y; arr_sx = m->x; arr_sy = m->y;
    }
  }
  gtk_widget_queue_draw(a);
  return TRUE;
}
static gboolean arr_motion(GtkWidget *a, GdkEventMotion *e, gpointer u) {
  if (!arr_drag) return TRUE;
  arr_drag->x = arr_sx + (int)((e->x - arr_px) / arr_k);
  arr_drag->y = arr_sy + (int)((e->y - arr_py) / arr_k);
  gtk_widget_queue_draw(a);
  return TRUE;
}
static gboolean arr_release(GtkWidget *a, GdkEventButton *e, gpointer u) {
  if (!arr_drag || e->button != 1) return TRUE;
  Mon *m = arr_drag;
  arr_drag = NULL;
  if (m->x != arr_sx || m->y != arr_sy) {
    GPtrArray *others = g_ptr_array_new();
    for (guint i = 0; i < mons->len; i++) if (mons->pdata[i] != m) g_ptr_array_add(others, mons->pdata[i]);
    mon_snap(m, others);
    /* si al moverla otra quedo suelta (3 o mas), tambien se pega */
    mon_arrange(others->len > 1 ? others->pdata[0] : m);
    g_ptr_array_free(others, TRUE);
    layout_apply();
  }
  gtk_widget_queue_draw(a);
  return TRUE;
}
static void arrange_section(GtkWidget *box) {
  section(box, "Arrangement");
  GtkWidget *l = gtk_label_new("Drag each screen to where it really is: the mouse crosses through the sides that touch.");
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
  gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 4);
  arr_area = gtk_drawing_area_new();
  gtk_widget_set_size_request(arr_area, -1, 230);
  gtk_widget_add_events(arr_area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK);
  g_signal_connect(arr_area, "draw", G_CALLBACK(arr_draw), NULL);
  g_signal_connect(arr_area, "button-press-event", G_CALLBACK(arr_press), NULL);
  g_signal_connect(arr_area, "motion-notify-event", G_CALLBACK(arr_motion), NULL);
  g_signal_connect(arr_area, "button-release-event", G_CALLBACK(arr_release), NULL);
  gtk_box_pack_start(GTK_BOX(box), arr_area, FALSE, FALSE, 0);
}
static void mon_widgets(Mon *m) { /* poner los combos sin disparar otro cambio */
  g_signal_handlers_block_matched(m->mc, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, m);
  g_signal_handlers_block_matched(m->sc, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, m);
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(m->mc), m->mode);
  char s[G_ASCII_DTOSTR_BUF_SIZE];
  g_ascii_formatd(s, sizeof s, "%g", m->scale);
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(m->sc), s);
  g_signal_handlers_unblock_matched(m->mc, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, m);
  g_signal_handlers_unblock_matched(m->sc, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, m);
}
static void mon_done(Mon *m, gboolean keep) {
  if (revert_id) { g_source_remove(revert_id); revert_id = 0; }
  if (revert_dlg) { gtk_widget_destroy(revert_dlg); revert_dlg = NULL; }
  if (keep) {
    mon_save(m);
    if (arr_area) { mon_arrange(mons->pdata[0]); layout_apply(); } /* cambio de tamano: volver a pegarlas */
  } else {
    mon_set(m, m->old_mode, m->old_scale);
    g_free(m->mode); m->mode = g_strdup(m->old_mode); m->scale = m->old_scale;
  }
  g_free(m->old_mode); m->old_mode = NULL;
  mon_widgets(m);
  if (arr_area) gtk_widget_queue_draw(arr_area);
}
static gboolean revert_tick(gpointer u) {
  if (--revert_left <= 0) { revert_id = 0; mon_done(u, FALSE); return G_SOURCE_REMOVE; }
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(revert_dlg), "Going back to the previous settings in %d seconds.", revert_left);
  return G_SOURCE_CONTINUE;
}
static void revert_resp(GtkDialog *d, int r, Mon *m) { mon_done(m, r == GTK_RESPONSE_ACCEPT); }
static void mon_changed(GtkComboBox *c, Mon *m) {
  if (m->old_mode) return; /* ya hay una pregunta abierta */
  const char *mode = gtk_combo_box_get_active_id(GTK_COMBO_BOX(m->mc)), *sc = gtk_combo_box_get_active_id(GTK_COMBO_BOX(m->sc));
  if (!mode || !sc) return;
  double scale = g_ascii_strtod(sc, NULL);
  if (!strcmp(mode, m->mode) && scale == m->scale) return;
  m->old_mode = m->mode; m->old_scale = m->scale;
  m->mode = g_strdup(mode); m->scale = scale;
  if (!mon_set(m, mode, scale)) {
    char *wh = g_strndup(mode, strcspn(mode, "@")); /* misma resolucion, la frecuencia que elija */
    if (!mon_set(m, wh, scale)) { g_free(wh); mon_done(m, FALSE); return; }
    g_free(m->mode); m->mode = wh;
  }
  /* como en Windows: si la pantalla se queda en negro, vuelve sola */
  revert_dlg = gtk_message_dialog_new(GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(c))), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                      GTK_BUTTONS_NONE, "Keep these display settings?");
  gtk_dialog_add_buttons(GTK_DIALOG(revert_dlg), "Revert", GTK_RESPONSE_REJECT, "Keep changes", GTK_RESPONSE_ACCEPT, NULL);
  gtk_dialog_set_default_response(GTK_DIALOG(revert_dlg), GTK_RESPONSE_REJECT);
  revert_left = 16;
  revert_tick(m);
  g_signal_connect(revert_dlg, "response", G_CALLBACK(revert_resp), m);
  gtk_widget_show(revert_dlg);
  revert_id = g_timeout_add_seconds(1, revert_tick, m);
}
static void display_page(GtkWidget *box) {
  char *out = NULL;
  int st = -1;
  JsonParser *jp = json_parser_new();
  if (!g_spawn_command_line_sync("wlr-randr --json", &out, NULL, &st, NULL) || st != 0 || !json_parser_load_from_data(jp, out, -1, NULL) ||
      !json_parser_get_root(jp) || !JSON_NODE_HOLDS_ARRAY(json_parser_get_root(jp))) {
    char *wr = g_find_program_in_path("wlr-randr");
    GtkWidget *l = gtk_label_new(wr ? "Could not read the displays." : "Install wlr-randr to change the resolution.");
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    g_free(wr); g_free(out); g_object_unref(jp);
    return;
  }
  mons = g_ptr_array_new();
  GtkWidget *top = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_pack_start(GTK_BOX(box), top, FALSE, FALSE, 0);
  JsonArray *a = json_node_get_array(json_parser_get_root(jp));
  for (guint i = 0; i < json_array_get_length(a); i++) {
    JsonObject *o = json_array_get_object_element(a, i);
    if (!o || !json_object_get_boolean_member_with_default(o, "enabled", FALSE)) continue;
    Mon *m = g_new0(Mon, 1);
    m->name = g_strdup(json_object_get_string_member_with_default(o, "name", "?"));
    m->scale = json_object_get_double_member_with_default(o, "scale", 1);
    JsonObject *pos = json_object_has_member(o, "position") ? json_object_get_object_member(o, "position") : NULL;
    if (pos) { m->x = json_object_get_int_member_with_default(pos, "x", 0); m->y = json_object_get_int_member_with_default(pos, "y", 0); }
    const char *tr = json_object_get_string_member_with_default(o, "transform", "normal");
    m->turned = strstr(tr, "90") || strstr(tr, "270");
    const char *mk = json_object_get_string_member_with_default(o, "make", ""), *md = json_object_get_string_member_with_default(o, "model", "");
    char *title = *mk || *md ? g_strdup_printf("%s %s", mk, md) : g_strdup(m->name);
    section(box, g_strstrip(title));
    g_free(title);
    m->mc = gtk_combo_box_text_new();
    JsonArray *ms = json_object_has_member(o, "modes") ? json_object_get_array_member(o, "modes") : NULL;
    GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (guint j = 0; ms && j < json_array_get_length(ms); j++) {
      JsonObject *x = json_array_get_object_element(ms, j);
      int w = json_object_get_int_member_with_default(x, "width", 0), h = json_object_get_int_member_with_default(x, "height", 0);
      double r = json_object_get_double_member_with_default(x, "refresh", 0);
      char rs[G_ASCII_DTOSTR_BUF_SIZE];
      char *id = g_strdup_printf("%dx%d@%s", w, h, g_ascii_formatd(rs, sizeof rs, "%.6f", r));
      if (!w || g_hash_table_contains(seen, id)) { g_free(id); continue; }
      gboolean pref = json_object_get_boolean_member_with_default(x, "preferred", FALSE);
      char *lab = r >= 1 ? g_strdup_printf("%d × %d, %.0f Hz%s", w, h, r, pref ? " (recommended)" : "")
                         : g_strdup_printf("%d × %d%s", w, h, pref ? " (recommended)" : ""); /* sin frecuencia conocida */
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(m->mc), id, lab);
      g_free(lab);
      if (json_object_get_boolean_member_with_default(x, "current", FALSE)) { g_free(m->mode); m->mode = g_strdup(id); }
      g_hash_table_add(seen, id);
    }
    g_hash_table_unref(seen);
    if (!m->mode) m->mode = g_strdup("");
    row(box, "Resolution", m->name, m->mc);
    m->sc = gtk_combo_box_text_new();
    static const char *const SC[] = {"1", "100%", "1.25", "125%", "1.5", "150%", "1.75", "175%", "2", "200%", "2.5", "250%", "3", "300%", NULL};
    for (int k = 0; SC[k]; k += 2) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(m->sc), SC[k], SC[k + 1]);
    char s[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(s, sizeof s, "%g", m->scale);
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(m->sc), s)) {
      char *pc = g_strdup_printf("%.0f%%", m->scale * 100);
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(m->sc), s, pc);
      g_free(pc);
    }
    row(box, "Scale", "Makes text, apps and the taskbar bigger", m->sc);
    mon_widgets(m);
    g_signal_connect(m->mc, "changed", G_CALLBACK(mon_changed), m);
    g_signal_connect(m->sc, "changed", G_CALLBACK(mon_changed), m);
    g_ptr_array_add(mons, m);
  }
  g_free(out);
  g_object_unref(jp);
  if (mons->len > 1) arrange_section(top);
}

static char *dnd_path(void) { return g_build_filename(g_get_user_runtime_dir(), "labwc-dnd", NULL); }
static void on_dnd(GObject *o, GParamSpec *p) {
  char *f = dnd_path();
  if (gtk_switch_get_active(GTK_SWITCH(o))) g_file_set_contents(f, "", 0, NULL); else g_unlink(f);
  g_free(f);
}
static void clear_clip(GtkButton *b, gpointer u) {
  GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(b))), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL,
                                        "Clear the clipboard history?");
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Pinned items are kept.");
  if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
    run("cliphist wipe");
    char *t = g_build_filename(g_get_user_cache_dir(), "labwc-clip", NULL);
    GDir *dir = g_dir_open(t, 0, NULL);
    const char *n;
    while (dir && (n = g_dir_read_name(dir))) { char *f = g_build_filename(t, n, NULL); g_unlink(f); g_free(f); }
    if (dir) g_dir_close(dir);
    g_free(t);
  }
  gtk_widget_destroy(d);
}

/* ---------- apps predeterminadas (labwc-mimeapps.list, solo para esta sesion) ---------- */
typedef struct { const char *title, *type; const char *const *all; } AppKind;
static const char *const WEB[] = {"x-scheme-handler/http", "x-scheme-handler/https", "text/html", NULL};
static const char *const DIRS[] = {"inode/directory", NULL};
static const char *const TXT[] = {"text/plain", "text/markdown", "application/json", "application/x-yaml", "application/xml", "text/x-csrc",
                                  "text/x-python", "text/x-shellscript", "application/x-shellscript", "text/x-log", "application/toml", NULL};
static const char *const ARC[] = {"application/zip", "application/x-7z-compressed", "application/vnd.rar", "application/x-tar",
                                  "application/x-compressed-tar", "application/x-xz-compressed-tar", "application/x-zstd-compressed-tar", NULL};
static const char *const IMG[] = {"image/png", "image/jpeg", "image/gif", "image/webp", "image/bmp", "image/svg+xml", NULL};
static const char *const VID[] = {"video/mp4", "video/x-matroska", "video/webm", "video/quicktime", "video/x-msvideo", NULL};
static const char *const AUD[] = {"audio/mpeg", "audio/flac", "audio/ogg", "audio/x-wav", "audio/mp4", NULL};
static const char *const PDF[] = {"application/pdf", NULL};
static const AppKind KINDS[] = {{"Web browser", "x-scheme-handler/https", WEB}, {"Files", "inode/directory", DIRS}, {"Text editor", "text/plain", TXT},
                                {"Pictures", "image/png", IMG}, {"Videos", "video/mp4", VID}, {"Music", "audio/mpeg", AUD},
                                {"PDF documents", "application/pdf", PDF},
                                {"Compressed files", "application/zip", ARC}};
static char *mime_path(void) { return g_build_filename(g_get_user_config_dir(), "labwc-mimeapps.list", NULL); }
static void on_app(GtkAppChooserButton *b, const AppKind *k) {
  GAppInfo *a = gtk_app_chooser_get_app_info(GTK_APP_CHOOSER(b));
  if (!a) return;
  char *p = mime_path();
  GKeyFile *m = g_key_file_new();
  g_key_file_load_from_file(m, p, G_KEY_FILE_KEEP_COMMENTS, NULL);
  GPtrArray *types = g_ptr_array_new();
  for (int i = 0; k->all[i]; i++) g_ptr_array_add(types, (gpointer)k->all[i]);
  /* fotos, videos, musica y texto: tambien todo lo demas de ese grupo que la app diga abrir */
  const char *slash = strchr(k->type, '/'), **sup = g_app_info_get_supported_types(a);
  if (sup && (g_str_has_prefix(k->type, "image/") || g_str_has_prefix(k->type, "video/") || g_str_has_prefix(k->type, "audio/") || g_str_has_prefix(k->type, "text/")))
    for (int i = 0; sup[i]; i++)
      if (!strncmp(sup[i], k->type, slash - k->type + 1) && strcmp(sup[i], "text/html")) g_ptr_array_add(types, (gpointer)sup[i]);
  for (guint i = 0; i < types->len; i++) {
    const char *type = g_ptr_array_index(types, i);
    /* el elegido primero; los anteriores quedan de respaldo */
    char *old = g_key_file_get_string(m, "Default Applications", type, NULL), *v;
    v = old && *old ? g_strdup_printf("%s;%s", g_app_info_get_id(a), old) : g_strdup(g_app_info_get_id(a));
    char **parts = g_strsplit(v, ";", -1);
    GString *s = g_string_new(NULL);
    GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
    for (int j = 0; parts[j]; j++)
      if (*parts[j] && !g_hash_table_contains(seen, parts[j])) { g_hash_table_add(seen, parts[j]); g_string_append_printf(s, "%s;", parts[j]); }
    g_key_file_set_string(m, "Default Applications", type, s->str);
    g_hash_table_unref(seen); g_string_free(s, TRUE); g_strfreev(parts); g_free(old); g_free(v);
  }
  g_ptr_array_free(types, TRUE);
  g_key_file_save_to_file(m, p, NULL);
  g_key_file_free(m); g_free(p); g_object_unref(a);
}
static void apps_page(GtkWidget *box) {
  char *p = mime_path();
  GKeyFile *m = g_key_file_new();
  g_key_file_load_from_file(m, p, 0, NULL);
  for (size_t i = 0; i < G_N_ELEMENTS(KINDS); i++) {
    GtkWidget *b = gtk_app_chooser_button_new(KINDS[i].type);
    char *cur = g_key_file_get_string(m, "Default Applications", KINDS[i].type, NULL);
    if (cur) { /* mostrar el que se usa en labwc */
      char **ids = g_strsplit(cur, ";", -1);
      for (int j = 0; ids[j]; j++) {
        GDesktopAppInfo *a = *ids[j] ? g_desktop_app_info_new(ids[j]) : NULL;
        if (a) {
          GtkTreeModel *tm = gtk_combo_box_get_model(GTK_COMBO_BOX(b));
          GtkTreeIter it;
          gboolean ok = gtk_tree_model_get_iter_first(tm, &it);
          for (int n = 0; ok; n++, ok = gtk_tree_model_iter_next(tm, &it)) {
            GAppInfo *x = NULL;
            gtk_tree_model_get(tm, &it, 0, &x, -1); /* columna 0: GAppInfo */
            if (x && G_IS_APP_INFO(x) && !g_strcmp0(g_app_info_get_id(x), ids[j])) { gtk_combo_box_set_active(GTK_COMBO_BOX(b), n); ok = FALSE; }
            if (x && G_IS_OBJECT(x)) g_object_unref(x);
          }
          g_object_unref(a);
          break;
        }
      }
      g_strfreev(ids);
      g_free(cur);
    }
    gtk_widget_set_size_request(b, 240, -1);
    g_signal_connect(b, "changed", G_CALLBACK(on_app), (gpointer)&KINDS[i]);
    row(box, KINDS[i].title, NULL, b);
  }
  g_key_file_free(m);
  g_free(p);
}

/* ---------- memoria ---------- */
static long kb(const char *path, const char *field) {
  char *s = NULL;
  long v = 0;
  if (g_file_get_contents(path, &s, NULL, NULL)) { char *p = strstr(s, field); if (p) v = atol(p + strlen(field)); }
  g_free(s);
  return v;
}
static long pid_of(const char *comm) {
  GDir *d = g_dir_open("/proc", 0, NULL);
  const char *n;
  long r = 0;
  while (d && !r && (n = g_dir_read_name(d))) {
    if (n[0] < '1' || n[0] > '9') continue;
    char *p = g_strdup_printf("/proc/%s/comm", n), *s = NULL;
    if (g_file_get_contents(p, &s, NULL, NULL) && !strcmp(g_strstrip(s), comm)) r = atol(n);
    g_free(p); g_free(s);
  }
  if (d) g_dir_close(d);
  return r;
}
static char *memory_text(void) {
  long total = kb("/proc/meminfo", "MemTotal:"), avail = kb("/proc/meminfo", "MemAvailable:");
  char *p = g_strdup_printf("/proc/%ld/status", pid_of("labwc"));
  long lab = kb(p, "RssAnon:") + kb(p, "RssShmem:");
  g_free(p);
  long sh = 0;
  GDir *d = g_dir_open("/proc", 0, NULL);
  const char *n;
  while (d && (n = g_dir_read_name(d))) {
    if (n[0] < '1' || n[0] > '9') continue;
    char *c = g_strdup_printf("/proc/%s/comm", n), *s = NULL;
    if (g_file_get_contents(c, &s, NULL, NULL) && !strcmp(g_strstrip(s), "labwc-shell")) {
      char *r = g_strdup_printf("/proc/%s/smaps_rollup", n);
      sh += kb(r, "\nPss:");
      g_free(r);
    }
    g_free(c); g_free(s);
  }
  if (d) g_dir_close(d);
  return g_strdup_printf("Desktop: %ld MB (labwc %ld MB, bar %ld MB)\nWhole system: %ld MB used of %ld MB", (lab + sh) / 1024, lab / 1024, sh / 1024,
                         (total - avail) / 1024, total / 1024);
}

/* ---------- restaurar ---------- */
static void rollback_files(GtkButton *b, gpointer data) {
  GtkWidget *d =
      gtk_message_dialog_new(GTK_WINDOW(main_win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK_CANCEL, "Undo the last installation or update?");
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Undoing the first installation removes the installed desktop files. Save your work first.");
  gint r = gtk_dialog_run(GTK_DIALOG(d));
  gtk_widget_destroy(d);
  if (r != GTK_RESPONSE_OK) return;
  g_autofree char *cmd = g_build_filename(g_get_home_dir(), ".local/bin/labwsex", NULL);
  g_autoptr(GError) err = NULL;
  g_autoptr(GSubprocess) proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE, &err, cmd, "rollback", NULL);
  g_autofree char *output = NULL;
  gboolean ok = proc && g_subprocess_communicate_utf8(proc, NULL, NULL, &output, NULL, &err) && g_subprocess_get_successful(proc);
  d = gtk_message_dialog_new(GTK_WINDOW(main_win), GTK_DIALOG_MODAL, ok ? GTK_MESSAGE_INFO : GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s",
                             err ? err->message : output);
  gtk_dialog_run(GTK_DIALOG(d));
  gtk_widget_destroy(d);
  if (ok) gtk_main_quit();
}
static void reset(GtkButton *b, gpointer win) {
  GtkComboBoxText *choice = g_object_get_data(G_OBJECT(b), "choice");
  g_autofree char *group = gtk_combo_box_get_active(GTK_COMBO_BOX(choice)) > 0 ? gtk_combo_box_text_get_active_text(choice) : NULL;
  g_autofree char *prompt = g_strdup_printf("Reset %s to defaults?", group ? group : "all settings");
  GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL, "%s", prompt);
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Wallpaper, default apps and clipboard history are not changed.");
  int r = gtk_dialog_run(GTK_DIALOG(d));
  gtk_widget_destroy(d);
  if (r != GTK_RESPONSE_OK) return;
  if (save_id) { g_source_remove(save_id); save_id = 0; }
  if (group)
    g_key_file_remove_group(kf, group, NULL);
  else {
    g_key_file_free(kf);
    kf = g_key_file_new();
  }
  if (!g_key_file_has_group(kf, "appearance")) g_key_file_set_string(kf, "appearance", "accent", "#0078d4"); /* escribe algo para que la barra note el cambio */
  need_apply = TRUE;
  do_save(NULL);
  /* reabrir con los valores nuevos */
  char *self = g_file_read_link("/proc/self/exe", NULL);
  char *v[] = {self, NULL};
  g_spawn_async(NULL, v, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
  g_free(self);
  gtk_main_quit();
}

static const char *CSS = /* Configuracion de Windows 10 en modo oscuro: plano, sin tarjetas ni esquinas redondas */
    "window, .sidebar, stack{background:#1f1f1f;color:#fff}"
    "stacksidebar list{background:#171717;border-right:none}"
    "stacksidebar row{padding:11px 20px;color:#fff;border-radius:0}stacksidebar row:hover{background:#2b2b2b}"
    "stacksidebar row:selected{background:transparent;color:#fff;box-shadow:inset 4px 0 0 @accent}stacksidebar row:selected:hover{background:#2b2b2b}"
    ".title{font-size:28px;font-weight:300;margin-bottom:4px}"
    ".section{color:#fff;font-size:17px;font-weight:600;margin-top:18px}"
    ".row{background:transparent;border-radius:0;padding:6px 2px;margin:0}"
    ".dim{color:#9a9a9a;font-size:12px}"
    "button,combobox button,entry,spinbutton{border-radius:0;background:#333;color:#fff;border:2px solid transparent;box-shadow:none;background-image:none}"
    "button:hover,combobox button:hover{border-color:#858585}button:active{background:#666}"
    "entry{background:#1f1f1f;border-color:#999}entry:focus{border-color:@accent}"
    "switch{min-width:40px;min-height:16px;background:transparent;border:2px solid #ccc;border-radius:10px;box-shadow:none}"
    "switch slider{min-width:10px;min-height:10px;margin:1px 3px;background:#ccc;border:none;border-radius:5px;box-shadow:none}"
    "switch:checked{background:@accent;border-color:@accent}switch:checked slider{background:#fff}"
    "switch image{color:transparent}"
    "scale trough{min-height:2px;background:#999;border:none;border-radius:0}scale highlight{background:@accent;border:none;border-radius:0}"
    "scale slider{min-width:8px;min-height:22px;margin:-10px 0;background:@accent;border:none;border-radius:4px;box-shadow:none}"
    "scale slider:hover{background:#fff}"
    "button.suggested-action{background:@accent;color:#fff}"
    "check,radio{border-radius:0;border:2px solid #ccc;background:transparent}radio{border-radius:10px}"
    "check:checked,radio:checked{background:@accent;border-color:@accent;color:#fff}"
    "progressbar progress,levelbar block.filled{background:@accent;border-radius:0}"
    "menu,.menu,popover,popover.background{background:#2b2b2b;border:1px solid #7a7a7a;border-radius:0}"
    "menuitem{padding:4px 12px}menuitem:hover{background:#414141}"
    "treeview:selected,row:selected,iconview:selected,.view:selected,selection{background:@accent;color:#fff}"
    ".nav{background:#171717}.nav row{padding:10px 18px;color:#fff;border-radius:0;background:transparent}.nav row:hover{background:#2b2b2b}"
    ".nav row:selected{background:transparent;color:#fff;box-shadow:inset 4px 0 0 @accent}.nav row:selected:hover{background:#2b2b2b}"
    ".nav image{color:#fff}.nav list{background:transparent}.navhead{font-size:12px;font-weight:600;color:#9a9a9a;padding:14px 0 4px 0}"
    ".onoff{color:#fff;margin-right:4px}";

/* colores de acento tambien para las ventanas de GTK (selector de archivos, colores, lista de compartir pantalla) */
static void theme_load(void) {
  char *accent = sget("appearance", "accent", "#0078d4");
  char *css = g_strdup_printf("@define-color accent %s;@define-color theme_selected_bg_color %s;@define-color accent_bg_color %s;"
                              "@define-color selected_bg_color %s;%s", accent, accent, accent, accent, CSS);
  int text_px = CLAMP(iget("appearance", "settings_px", 14), 11, 22);
  char *scaled = g_strdup_printf("%s window{font-size:%dpx} .dim,.navhead{font-size:%dpx}", css, text_px, MAX(11, text_px - 2));
  g_free(css); css = scaled;
  GtkCssProvider *pv = gtk_css_provider_new();
  gtk_css_provider_load_from_data(pv, css, -1, NULL);
  gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(pv), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref(pv);
  g_free(css); g_free(accent);
}

static void pg_personalization(GtkWidget *b) {
  section(b, "Colors");
  GtkWidget *cb = gtk_color_button_new();
  GdkRGBA rgba;
  char *accent = sget("appearance", "accent", "#0078d4");
  gdk_rgba_parse(&rgba, accent);
  gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(cb), &rgba);
  g_signal_connect(cb, "color-set", G_CALLBACK(on_color), key("appearance", "accent", TRUE));
  row(b, "Accent color", "Start button, selected items and highlights", cb);
  sw(b, "Compact taskbar icons", "Less space between the icons next to the clock, like Windows 10", "bar", "compact", FALSE, FALSE);
  section(b, "Background");
  button(b, "Wallpaper", "A picture or a solid color", "Change...", G_CALLBACK(wallpaper));
  button(b, "Lock screen", "Same picture as the desktop unless you pick another", "Change...", G_CALLBACK(lock_bg));
  GtkWidget *dm = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 80, 5);
  gtk_scale_set_value_pos(GTK_SCALE(dm), GTK_POS_LEFT);
  gtk_scale_set_digits(GTK_SCALE(dm), 0);
  gtk_widget_set_size_request(dm, 220, -1);
  gtk_range_set_value(GTK_RANGE(dm), iget("lock", "dim", 40));
  g_signal_connect(dm, "value-changed", G_CALLBACK(on_dim), NULL);
  row(b, "Lock screen dimming", "How much darker the picture looks when locked (%)", dm);
  section(b, "Desktop");
  sw(b, "Desktop icons", "The files in your Desktop folder", "desktop", "show_icons", TRUE, FALSE);
  sw(b, "Recycle Bin", "Shown on the desktop", "desktop", "show_recycle_bin", TRUE, FALSE);
  section(b, "Windows");
  sw(b, "Move windows with Alt", "Hold Alt and drag with the left button to move, right button to resize, double-click to maximize", "windows", "alt_drag", FALSE, TRUE);
  section(b, "Text and icons");
  spin(b, "Window title bar height", "In pixels (default 30). Buttons, icons and text follow it", "appearance", "title_h", 30, 20, 48, TRUE);
  theme_combo(b, "Icons", "appearance", "icon_theme", "Papirus-Dark", FALSE);
  const char *ec = g_getenv("XCURSOR_THEME");
  theme_combo(b, "Mouse pointer", "appearance", "cursor_theme", ec ? ec : "default", TRUE);
  const char *es = g_getenv("XCURSOR_SIZE");
  combo(b, "Pointer size", NULL, "appearance", "cursor_size", es ? es : "24", TRUE, "24", "Normal (24)", "32", "Large (32)", "48", "Extra large (48)", NULL);
  g_free(accent);
}

static void pg_taskbar(GtkWidget *b) {
  section(b, "Position");
  combo(b, "Taskbar location", NULL, "bar", "position", "bottom", TRUE, "bottom", "Bottom", "top", "Top", NULL);
  spin(b, "Height", "In pixels (default 40)", "bar", "height", 40, 28, 64, FALSE);
  sw(b, "Show taskbar on all displays", "Off: only on the laptop screen (or the first one)", "bar", "all_displays", TRUE, FALSE);
  section(b, "Apps on the taskbar");
  sw(b, "Show labels", "Off: only icons, like Windows", "bar", "labels", TRUE, FALSE);
  sw(b, "Combine buttons", "Windows of the same app share one button", "bar", "combine", FALSE, FALSE);
  sw(b, "Window thumbnails", "Turn off to show only icons and titles on hover", "bar", "window_thumbnails", TRUE, FALSE);
  section(b, "Start button");
  start_button(b);
  section(b, "Clock");
  sw(b, "24-hour clock", NULL, "bar", "clock_24h", FALSE, FALSE);
  sw(b, "Show the date", NULL, "bar", "show_date", TRUE, FALSE);
  section(b, "Buttons");
  sw(b, "Battery percentage", "Next to the battery icon", "bar", "battery_percent", FALSE, FALSE);
  sw(b, "Always show all icons in the notification area", "Off: you can drag icons into the ^ box to hide them", "bar", "tray_all", FALSE, FALSE);
  sw(b, "Network", "Off: it goes in the ^ box", "bar", "show_network", TRUE, FALSE);
  sw(b, "Volume", "Off: it goes in the ^ box", "bar", "show_volume", TRUE, FALSE);
  sw(b, "Battery", "Off: it goes in the ^ box", "bar", "show_battery", TRUE, FALSE);
  sw(b, "Bluetooth", "Off: it goes in the ^ box", "bar", "show_bluetooth", FALSE, FALSE);
  sw(b, "Keyboard language", "Only when you use more than one", "bar", "show_layout", TRUE, FALSE);
  sw(b, "Power", NULL, "bar", "show_power", FALSE, FALSE);
  sw(b, "Show desktop", "The small button at the far end", "bar", "show_desktop_button", TRUE, FALSE);
  section(b, "System monitor");
  meter_row(b, "Memory (RAM)", "meter_ram", "meter_ram_text", "RAM");
  meter_row(b, "Processor (CPU)", "meter_cpu", "meter_cpu_text", "CPU");
  meter_row(b, "Network use", "meter_net", "meter_net_text", "NET");
  sw(b, "Processor temperature", "Shows the number, like 54°C", "bar", "meter_temp", FALSE, FALSE);
  sw(b, "Processor speed", "The fastest core right now, in GHz", "bar", "meter_freq", FALSE, FALSE);
}

static void pg_keyboard___mouse(GtkWidget *b) {
  section(b, "Keyboard");
  const char *el = g_getenv("XKB_DEFAULT_LAYOUT"), *ev = g_getenv("XKB_DEFAULT_VARIANT");
  languages(b, el && *el ? el : "us", ev ? ev : "");
  combo(b, "Switch language with", NULL, "keyboard", "switch", "grp:win_space_toggle", TRUE, "grp:win_space_toggle", "Win + Space", "grp:alt_shift_toggle",
        "Alt + Shift", "grp:ctrl_shift_toggle", "Ctrl + Shift", "grp:caps_toggle", "Caps Lock", NULL);
  section(b, "Mouse");
  slider(b, "Pointer speed", NULL, "mouse", "speed", sget("touchpad", "speed", "0"), -1, 1, 0.1);
  sw(b, "Mouse acceleration", "Off is better for games: the pointer moves the same at any speed", "mouse", "acceleration", FALSE, TRUE);
  section(b, "Touchpad");
  sw(b, "Tap to click", NULL, "touchpad", "tap", TRUE, TRUE);
  sw(b, "Natural scrolling", "Content moves with your fingers", "touchpad", "natural_scroll", TRUE, TRUE);
  sw(b, "Turn off touchpad while typing", "Leave off to move and type at the same time (games)", "touchpad", "disable_while_typing", FALSE, TRUE);
  slider(b, "Pointer speed", NULL, "touchpad", "speed", g_strdup("0"), -1, 1, 0.1);
  slider(b, "Scrolling speed", "How far two fingers move the page", "touchpad", "scroll", g_strdup("1.0"), 0.2, 2, 0.1);
}

static void pg_shortcuts(GtkWidget *b) {
  shortcuts_page(b);
}

static void pg_start_menu(GtkWidget *b) {
  section(b, "Start menu");
  sw(b, "Most used apps first", "Apps you open more appear at the top", "start_menu", "most_used_first", TRUE, FALSE);
  spin(b, "Apps shown", "Rows visible before scrolling", "start_menu", "rows", 10, 5, 16, FALSE);
  spin(b, "Width", "App list, in pixels (default 320). Pinned tiles: drag the edge of the menu", "start_menu", "width", 320, 280, 900, FALSE);
  section(b, "Alt + Tab");
  combo(b, "Window switcher", NULL, "alttab", "style", "thumbnail", TRUE, "thumbnail", "Boxes with icon and name", "classic", "List", NULL);
  combo(b, "Show on", NULL, "alttab", "output", "focused", TRUE, "focused", "Current screen", "all", "All screens", NULL);
}

static void pg_power(GtkWidget *b) {
  section(b, "When I'm away");
  sw(b, "Dim the screen before", "Lowers the brightness 30 seconds before locking or sleeping", "power", "dim_before_lock", TRUE, FALSE);
  combo(b, "Lock the screen after", "Videos playing keep it awake", "power", "lock_minutes", "10", FALSE, "0", "Never", "5", "5 minutes", "10", "10 minutes",
        "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  gboolean bat = has_battery();
  combo(b, bat ? "Turn off the screen after (on battery)" : "Turn off the screen after", "Saves the most battery. Move the mouse to turn it on",
        "power", bat ? "screen_off_minutes_battery" : "screen_off_minutes", bat ? "5" : "10", FALSE, "0", "Never", "1", "1 minute", "2", "2 minutes",
        "3", "3 minutes", "5", "5 minutes", "10", "10 minutes", "15", "15 minutes", "30", "30 minutes", NULL);
  if (bat)
    combo(b, "Turn off the screen after (plugged in)", NULL, "power", "screen_off_minutes", "10", FALSE, "0", "Never", "5", "5 minutes", "10",
          "10 minutes", "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  if (bat)
    combo(b, "Sleep after (on battery)", NULL, "power", "suspend_minutes_battery", "15", FALSE, "0", "Never", "5", "5 minutes", "10", "10 minutes",
          "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  combo(b, bat ? "Sleep after (plugged in)" : "Sleep after", NULL, "power", "suspend_minutes", "30", FALSE, "0", "Never", "15", "15 minutes", "30",
        "30 minutes", "60", "1 hour", "120", "2 hours", NULL);
  power_page(b);
}

static void shot_folder(GtkButton *button, gpointer data) {
  GtkWidget *d = gtk_file_chooser_dialog_new("Screenshots", GTK_WINDOW(main_win), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, "Cancel", GTK_RESPONSE_CANCEL,
                                             "Use default", GTK_RESPONSE_REJECT, "Select", GTK_RESPONSE_ACCEPT, NULL);
  g_autofree char *file = g_build_filename(cfg, "screenshots-dir", NULL);
  int r = gtk_dialog_run(GTK_DIALOG(d));
  g_autofree char *dir = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
  gtk_widget_destroy(d);
  if (r != GTK_RESPONSE_ACCEPT && r != GTK_RESPONSE_REJECT) return;
  if (r == GTK_RESPONSE_REJECT) g_clear_pointer(&dir, g_free);
  if (!g_file_set_contents(file, dir ? dir : "", -1, NULL)) {
    GtkWidget *msg =
        gtk_message_dialog_new(GTK_WINDOW(main_win), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Could not save the screenshot folder.");
    gtk_dialog_run(GTK_DIALOG(msg));
    gtk_widget_destroy(msg);
    return;
  }
  gtk_button_set_label(button, dir ? "Change folder" : "Default folder");
  gtk_widget_set_tooltip_text(GTK_WIDGET(button), dir ? dir : "Pictures/Screenshots");
}
static void pg_display(GtkWidget *b) {
  section(b, "Text size");
  spin(b, "Desktop text", "Taskbar, menus and panels in pixels (default 13)", "appearance", "font_px", 13, 10, 20, FALSE);
  spin(b, "Settings text", "In pixels. Reopen Settings to apply (default 14)", "appearance", "settings_px", 14, 11, 22, FALSE);
  section(b, "Color");
  sw(b, "Night light", "Warmer colors that are easier on the eyes at night", "display", "night_light", FALSE, FALSE);
  display_page(b);
  g_autofree char *file = g_build_filename(cfg, "screenshots-dir", NULL), *dir = NULL;
  g_file_get_contents(file, &dir, NULL, NULL);
  GtkWidget *choose = button(b, "Screenshots", "Print Screen and Win + Shift + S", "Choose folder", G_CALLBACK(shot_folder));
  gtk_widget_set_tooltip_text(choose, dir && *dir ? dir : "Pictures/Screenshots");
}

static void pg_notifications(GtkWidget *b) {
  spin(b, "History", "Recent notifications to keep (0 disables history)", "notifications", "history", 20, 0, 20, FALSE);
  GtkWidget *entry = gtk_entry_new();
  g_autofree char *apps = sget("notifications", "muted", "");
  gtk_entry_set_max_length(GTK_ENTRY(entry), 63);
  gtk_entry_set_text(GTK_ENTRY(entry), apps);
  gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Firefox, Discord");
  g_signal_connect(entry, "changed", G_CALLBACK(on_entry_text), key("notifications", "muted", FALSE));
  row(b, "Mute pop-ups", "App names separated by commas", entry);
  GtkWidget *dnd = gtk_switch_new();
  char *df = dnd_path();
  gtk_switch_set_active(GTK_SWITCH(dnd), g_file_test(df, G_FILE_TEST_EXISTS));
  g_free(df);
  g_signal_connect(dnd, "notify::active", G_CALLBACK(on_dnd), NULL);
  row(b, "Do not disturb", "Notifications go straight to the list", dnd);
  spin(b, "Show notifications for", "Seconds", "notifications", "timeout", 6, 2, 30, FALSE);
  combo(b, "Position", NULL, "notifications", "position", "bottom-right", FALSE, "bottom-right", "Bottom right", "top-right", "Top right", NULL);
}

static void pg_clipboard(GtkWidget *b) {
  sw(b, "Keep history after restarting", "Text and pictures stay in Win + V", "clipboard", "keep_after_restart", TRUE, FALSE);
  spin(b, "Items to remember", NULL, "clipboard", "max_items", 25, 5, 200, FALSE);
  sw(b, "Paste automatically", "Choosing an item in Win + V pastes it right away", "clipboard", "auto_paste", TRUE, FALSE);
  spin(b, "Items shown in Win + V", "Rows visible before scrolling", "clipboard", "rows", 8, 4, 14, FALSE);
  button(b, "Clear history", "Pinned items are kept", "Clear", G_CALLBACK(clear_clip));
}

static void pg_default_apps(GtkWidget *b) {
  apps_page(b);
}

/* ---------- paginas que leen el sistema: Bluetooth, Sonido, Red, Fecha y hora ----------
 * Usan las herramientas de siempre (bluetoothctl, pactl, nmcli, timedatectl); al terminar una accion la pagina se vuelve a armar */
static char *sh_out(const char *cmd) {
  char *argv[] = {"/bin/sh", "-c", (char *)cmd, NULL}, *out = NULL;
  if (!g_spawn_sync(NULL, argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, NULL, NULL)) return g_strdup("");
  return out ? out : g_strdup("");
}
static void page_refresh(GtkWidget *box) {
  void (*build)(GtkWidget *) = g_object_get_data(G_OBJECT(box), "rebuild");
  if (!build) return;
  GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
  for (GList *l = ch ? ch->next : NULL; l; l = l->next) gtk_widget_destroy(l->data); /* el primero es el titulo */
  g_list_free(ch);
  build(box);
  gtk_widget_show_all(box);
}
static void text_row(GtkWidget *box, const char *text);
/* The startup list contains desktop IDs, never command lines. Only labwc reads it. */
static const char *auth_agent(void) {
  static const char *const agents[] = {
    "/usr/lib/polkit-gnome/polkit-gnome-authentication-agent-1",
    "/usr/libexec/polkit-gnome-authentication-agent-1",
    "/usr/lib/policykit-1-gnome/polkit-gnome-authentication-agent-1",
    "/usr/lib/polkit-kde-authentication-agent-1",
    "/usr/libexec/polkit-kde-authentication-agent-1",
    "/usr/lib/x86_64-linux-gnu/libexec/polkit-kde-authentication-agent-1",
    "/usr/bin/lxqt-policykit-agent", "/usr/bin/mate-polkit", NULL
  };
  for (int i = 0; agents[i]; i++) if (access(agents[i], X_OK) == 0) return agents[i];
  return NULL;
}
static void start_session_apps(void) {
  const char *agent = auth_agent();
  if (agent && bget("startup", "authentication", FALSE)) run(agent);
  g_auto(GStrv) ids = g_key_file_get_string_list(kf, "startup", "apps", NULL, NULL);
  g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
  for (int i = 0; ids && ids[i]; i++) {
    if (!g_str_has_suffix(ids[i], ".desktop") || strchr(ids[i], '/') || !g_hash_table_add(seen, ids[i])) continue;
    g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new(ids[i]);
    if (app && !g_desktop_app_info_get_is_hidden(app)) g_app_info_launch(G_APP_INFO(app), NULL, NULL, NULL);
  }
}
static void edit_startup(GtkButton *button, gpointer box) {
  GtkComboBox *picker = g_object_get_data(G_OBJECT(button), "picker");
  const char *id = picker ? gtk_combo_box_get_active_id(picker) : g_object_get_data(G_OBJECT(button), "remove");
  if (!id) return;
  g_auto(GStrv) ids = g_key_file_get_string_list(kf, "startup", "apps", NULL, NULL);
  g_autoptr(GPtrArray) updated = g_ptr_array_new();
  for (int i = 0; ids && ids[i]; i++)
    if (strcmp(ids[i], id)) g_ptr_array_add(updated, ids[i]);
  if (picker) g_ptr_array_add(updated, (gpointer)id);
  if (updated->len) g_key_file_set_string_list(kf, "startup", "apps", (const char *const *)updated->pdata, updated->len);
  else g_key_file_remove_key(kf, "startup", "apps", NULL);
  changed(FALSE);
  page_refresh(box);
}
static int app_order(gconstpointer a, gconstpointer b) {
  return g_utf8_collate(g_app_info_get_display_name((GAppInfo *)a), g_app_info_get_display_name((GAppInfo *)b));
}
static void pg_startup(GtkWidget *b) {
  section(b, "Launch at sign-in");
  text_row(b, "Only applies to labwc. Removing an app here does not uninstall it.");
  g_auto(GStrv) ids = g_key_file_get_string_list(kf, "startup", "apps", NULL, NULL);
  for (int i = 0; ids && ids[i]; i++) {
    g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new(ids[i]);
    GtkWidget *remove = gtk_button_new_with_label("Remove");
    g_object_set_data_full(G_OBJECT(remove), "remove", g_strdup(ids[i]), g_free);
    g_signal_connect(remove, "clicked", G_CALLBACK(edit_startup), b);
    row(b, app ? g_app_info_get_display_name(G_APP_INFO(app)) : ids[i], app ? NULL : "App unavailable", remove);
  }
  GtkWidget *picker = gtk_combo_box_text_new();
  GList *apps = g_list_sort(g_app_info_get_all(), app_order);
  for (GList *it = apps; it; it = it->next) {
    GAppInfo *a = it->data;
    const char *id = g_app_info_get_id(a);
    if (id && g_app_info_should_show(a) && (!ids || !g_strv_contains((const gchar *const *)ids, id)))
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(picker), id, g_app_info_get_display_name(a));
  }
  g_list_free_full(apps, g_object_unref);
  gtk_combo_box_set_active(GTK_COMBO_BOX(picker), 0);
  GtkWidget *add = gtk_button_new_with_label("Add");
  g_object_set_data(G_OBJECT(add), "picker", picker);
  gtk_widget_set_sensitive(add, gtk_combo_box_get_active(GTK_COMBO_BOX(picker)) >= 0);
  g_signal_connect(add, "clicked", G_CALLBACK(edit_startup), b);
  GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_box_pack_start(GTK_BOX(line), picker, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(line), add, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(b), line, FALSE, FALSE, 0);
  section(b, "Administrator prompts");
  if (auth_agent())
    sw(b, "Graphical authentication", "Start a polkit agent at sign-in. Leave off if another agent already runs.", "startup", "authentication", FALSE, FALSE);
  else text_row(b, "Install a polkit agent such as lxqt-policykit to enable graphical prompts.");
}
static void open_uri(GtkWidget *button, gpointer uri) {
  g_autoptr(GError) error = NULL;
  if (gtk_show_uri_on_window(GTK_WINDOW(main_win), uri, GDK_CURRENT_TIME, &error)) return;
  GtkWidget *msg = gtk_message_dialog_new(GTK_WINDOW(main_win), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                          GTK_BUTTONS_CLOSE, "%s", error->message);
  gtk_dialog_run(GTK_DIALOG(msg));
  gtk_widget_destroy(msg);
}
static void pg_printers(GtkWidget *b) {
  section(b, "Printers and print jobs");
  g_autofree char *tool = g_find_program_in_path("system-config-printer");
  if (tool) {
    GtkWidget *open = gtk_button_new_with_label("Open");
    g_signal_connect_swapped(open, "clicked", G_CALLBACK(run), "system-config-printer");
    row(b, "Printer settings", "Add printers and change defaults", open);
  }
  GtkWidget *cups = gtk_button_new_with_label("Open CUPS");
  g_signal_connect(cups, "clicked", G_CALLBACK(open_uri), "http://localhost:631/");
  row(b, "Local print server", "Requires CUPS and its web interface on this computer", cups);
  g_autofree char *lpstat = g_find_program_in_path("lpstat");
  if (lpstat) {
    g_autofree char *status = sh_out("LC_ALL=C timeout 3 lpstat -p -d 2>&1");
    text_row(b, g_strstrip(status));
    GtkWidget *refresh = gtk_button_new_with_label("Refresh");
    g_signal_connect_swapped(refresh, "clicked", G_CALLBACK(page_refresh), b);
    gtk_box_pack_start(GTK_BOX(b), refresh, FALSE, FALSE, 0);
  } else text_row(b, "Install the CUPS client tools to list printers here.");
}

static void bg_done(GPid pid, gint st, gpointer box) { g_spawn_close_pid(pid); if (box) page_refresh(box); }
static void sh_async(const char *cmd, GtkWidget *box) {
  char *argv[] = {"/bin/sh", "-c", (char *)cmd, NULL};
  GPid pid;
  if (g_spawn_async(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &pid, NULL))
    g_child_watch_add(pid, bg_done, box);
}
/* lo que necesita la contrasena de administrador: en una terminal (no hay agente de polkit en la sesion) */
static void sh_admin(const char *cmd, GtkWidget *box) {
  char *inner = g_strdup_printf("echo 'Enter your password to change this setting'; echo; %s || { echo; echo 'Could not change it. Press Enter.'; read x; }", cmd);
  char *q = g_shell_quote(inner);
  char *full = g_strdup_printf("foot -T Administrator -W 70x8 sh -c %s", q);
  sh_async(full, box);
  g_free(inner); g_free(q); g_free(full);
}
static void on_cmd_btn(GtkButton *b, gpointer box) {
  const char *cmd = g_object_get_data(G_OBJECT(b), "cmd");
  gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
  const char *busy = g_object_get_data(G_OBJECT(b), "busy");
  if (busy) gtk_button_set_label(b, busy);
  sh_async(cmd, box);
}
static GtkWidget *cmd_btn(const char *label, const char *cmd, const char *busy, GtkWidget *box) {
  GtkWidget *b = gtk_button_new_with_label(label);
  g_object_set_data_full(G_OBJECT(b), "cmd", g_strdup(cmd), g_free);
  if (busy) g_object_set_data(G_OBJECT(b), "busy", (gpointer)busy);
  g_signal_connect(b, "clicked", G_CALLBACK(on_cmd_btn), box);
  return b;
}
static GtkWidget *hbox2(GtkWidget *a, GtkWidget *b) {
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  if (a) gtk_box_pack_start(GTK_BOX(h), a, FALSE, FALSE, 0);
  if (b) gtk_box_pack_start(GTK_BOX(h), b, FALSE, FALSE, 0);
  return h;
}
static void text_row(GtkWidget *box, const char *t) {
  GtkWidget *l = gtk_label_new(t);
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim");
  gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 4);
}
/* interruptor que corre un comando al cambiar */
static void on_cmd_switch(GObject *o, GParamSpec *p, gpointer box) {
  const char *on = g_object_get_data(o, "on"), *off = g_object_get_data(o, "off");
  gboolean admin = GPOINTER_TO_INT(g_object_get_data(o, "admin"));
  const char *c = gtk_switch_get_active(GTK_SWITCH(o)) ? on : off;
  if (admin) sh_admin(c, box); else sh_async(c, box);
}
static GtkWidget *cmd_switch(GtkWidget *box, const char *title, const char *sub, gboolean state, const char *on, const char *off, gboolean admin) {
  GtkWidget *s = gtk_switch_new(), *l = gtk_label_new(state ? "On" : "Off");
  gtk_switch_set_active(GTK_SWITCH(s), state);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "onoff");
  g_object_set_data_full(G_OBJECT(s), "on", g_strdup(on), g_free);
  g_object_set_data_full(G_OBJECT(s), "off", g_strdup(off), g_free);
  g_object_set_data(G_OBJECT(s), "admin", GINT_TO_POINTER(admin));
  g_signal_connect(s, "notify::active", G_CALLBACK(on_cmd_switch), box);
  g_signal_connect(s, "notify::active", G_CALLBACK(onoff_set), l);
  row(box, title, sub, hbox2(l, s));
  return s;
}

/* ----- Bluetooth ----- */
static void pg_bluetooth(GtkWidget *b) {
  char *show = sh_out("bluetoothctl show");
  if (!strstr(show, "Controller")) { text_row(b, "No Bluetooth adapter was found."); g_free(show); return; }
  gboolean on = strstr(show, "Powered: yes") != NULL;
  g_free(show);
  cmd_switch(b, "Bluetooth", NULL, on, "bluetoothctl power on", "bluetoothctl power off", FALSE);
  if (!on) { text_row(b, "Turn on Bluetooth to connect headphones, speakers, mice and other devices."); return; }
  section(b, "Your devices");
  char *pl = sh_out("bluetoothctl devices Paired");
  char **ln = g_strsplit(pl, "\n", -1);
  int n = 0;
  GString *paired = g_string_new("");
  char *connected = sh_out("bluetoothctl devices Connected"); /* una sola consulta para todos */
  for (char **l = ln; *l; l++) {
    char mac[18] = "";
    if (strncmp(*l, "Device ", 7) || strlen(*l) < 25) continue;
    memcpy(mac, *l + 7, 17);
    const char *name = *l + 25;
    g_string_append_printf(paired, "%s ", mac);
    gboolean conn = strstr(connected, mac) != NULL;
    char *act = g_strdup_printf("bluetoothctl %s %s", conn ? "disconnect" : "connect", mac), *rm = g_strdup_printf("bluetoothctl remove %s", mac);
    row(b, name, conn ? "Connected" : "Not connected",
        hbox2(cmd_btn(conn ? "Disconnect" : "Connect", act, conn ? "Disconnecting…" : "Connecting…", b), cmd_btn("Remove device", rm, "Removing…", b)));
    g_free(act); g_free(rm);
    n++;
  }
  if (!n) text_row(b, "No devices yet.");
  g_strfreev(ln); g_free(pl); g_free(connected);
  section(b, "Add a device");
  row(b, "Find devices nearby", "Put the device in pairing mode first",
      cmd_btn("Search", "bluetoothctl --timeout 10 scan on", "Searching…", b));
  char *all = sh_out("bluetoothctl devices");
  ln = g_strsplit(all, "\n", -1);
  for (char **l = ln; *l; l++) {
    char mac[18] = "";
    if (strncmp(*l, "Device ", 7) || strlen(*l) < 25) continue;
    memcpy(mac, *l + 7, 17);
    const char *name = *l + 25;
    if (strstr(paired->str, mac)) continue;
    char dashed[18];
    g_strlcpy(dashed, mac, sizeof dashed);
    for (char *q = dashed; *q; q++) if (*q == ':') *q = '-';
    if (!strcmp(name, dashed)) continue; /* sin nombre: no se sabe que es */
    char *pair = g_strdup_printf("bluetoothctl --timeout 20 pair %s && bluetoothctl trust %s && bluetoothctl connect %s", mac, mac, mac);
    row(b, name, NULL, cmd_btn("Pair", pair, "Pairing…", b));
    g_free(pair);
  }
  g_strfreev(ln); g_free(all);
  g_string_free(paired, TRUE);
}

/* ----- Sonido ----- */
static JsonArray *pa_list(const char *what, JsonParser **keep) {
  char *c = g_strdup_printf("pactl -f json list %s", what), *out = sh_out(c);
  g_free(c);
  JsonParser *p = json_parser_new();
  JsonArray *a = NULL;
  if (*out && json_parser_load_from_data(p, out, -1, NULL) && json_parser_get_root(p) && JSON_NODE_HOLDS_ARRAY(json_parser_get_root(p))) a = json_node_get_array(json_parser_get_root(p));
  g_free(out);
  *keep = p;
  return a;
}
static int pa_vol(JsonObject *o) { /* % del primer canal */
  JsonObject *v = json_object_has_member(o, "volume") ? json_object_get_object_member(o, "volume") : NULL;
  if (!v) return 0;
  GList *m = json_object_get_members(v);
  int pct = 0;
  if (m) {
    JsonObject *ch = json_object_get_object_member(v, m->data);
    if (ch && json_object_has_member(ch, "value_percent")) pct = atoi(json_object_get_string_member(ch, "value_percent"));
  }
  g_list_free(m);
  return pct;
}
static void on_pa_combo(GtkComboBox *c, gpointer what) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (!id) return;
  char *q = g_shell_quote(id), *cmd = g_strdup_printf("pactl set-default-%s %s", (char *)what, q);
  sh_async(cmd, g_object_get_data(G_OBJECT(c), "box"));
  g_free(q); g_free(cmd);
}
/* el volumen se manda cuando el control se detiene un momento: no un pactl por cada pixel arrastrado */
static guint pa_t;
static GtkRange *pa_r;
static gboolean pa_send(gpointer u) {
  pa_t = 0;
  char *cmd = g_strdup_printf("pactl %s %d%%", (char *)g_object_get_data(G_OBJECT(pa_r), "t"), (int)gtk_range_get_value(pa_r));
  sh_async(cmd, NULL);
  g_free(cmd);
  return G_SOURCE_REMOVE;
}
static void pa_gone(GtkWidget *w, gpointer u) { if (pa_r == GTK_RANGE(w)) { if (pa_t) { g_source_remove(pa_t); pa_send(NULL); } pa_r = NULL; } }
static void on_pa_scale(GtkRange *r, gpointer target) {
  if (pa_t && pa_r != r) { g_source_remove(pa_t); pa_send(NULL); } /* otro control: mandar el anterior ya */
  pa_r = r;
  if (pa_t) g_source_remove(pa_t);
  pa_t = g_timeout_add(80, pa_send, NULL);
}
static GtkWidget *vol_scale(int val, const char *target) {
  GtkWidget *s = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 1);
  gtk_range_set_value(GTK_RANGE(s), val);
  gtk_scale_set_value_pos(GTK_SCALE(s), GTK_POS_LEFT);
  gtk_scale_set_digits(GTK_SCALE(s), 0);
  gtk_widget_set_size_request(s, 220, -1);
  g_object_set_data_full(G_OBJECT(s), "t", g_strdup(target), g_free);
  g_signal_connect(s, "value-changed", G_CALLBACK(on_pa_scale), g_object_get_data(G_OBJECT(s), "t"));
  g_signal_connect(s, "destroy", G_CALLBACK(pa_gone), NULL);
  return s;
}
static void pa_device(GtkWidget *b, const char *kind, const char *what, const char *title) {
  JsonParser *p;
  JsonArray *a = pa_list(kind, &p);
  char *defcmd = g_strdup_printf("pactl get-default-%s", what), *def = g_strstrip(sh_out(defcmd));
  GtkWidget *c = gtk_combo_box_text_new();
  int vol = -1, n = 0, muted = -1;
  for (guint i = 0; a && i < json_array_get_length(a); i++) {
    JsonObject *o = json_array_get_object_element(a, i);
    const char *name = json_object_get_string_member(o, "name"), *desc = json_object_get_string_member(o, "description");
    if (!name || g_str_has_suffix(name, ".monitor")) continue;
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), name, desc ? desc : name);
    if (!strcmp(name, def)) {
      vol = pa_vol(o);
      if (json_object_has_member(o, "mute")) muted = json_object_get_boolean_member(o, "mute");
    }
    n++;
  }
  section(b, title);
  if (!n) { g_object_ref_sink(c); g_object_unref(c); text_row(b, "No audio devices detected."); g_free(def); g_free(defcmd); g_object_unref(p); return; }
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), def);
  g_object_set_data(G_OBJECT(c), "box", b);
  g_signal_connect(c, "changed", G_CALLBACK(on_pa_combo), (gpointer)what);
  row(b, !strcmp(what, "sink") ? "Choose your output device" : "Choose your input device", NULL, c);
  if (vol >= 0) {
    gboolean output = !strcmp(what, "sink");
    const char *target = output ? "@DEFAULT_SINK@" : "@DEFAULT_SOURCE@";
    g_autofree char *cmd = g_strdup_printf("pactl set-%s-mute %s toggle", what, target);
    if (muted >= 0) row(b, output ? "Speakers" : "Microphone", NULL,
                    cmd_btn(muted ? "Unmute" : "Mute", cmd, "Updating…", b));
    char *t = g_strdup_printf("set-%s-volume @DEFAULT_%s@", what, !strcmp(what, "sink") ? "SINK" : "SOURCE");
    row(b, !strcmp(what, "sink") ? "Volume" : "Input volume", NULL, vol_scale(vol, t));
    g_free(t);
  }
  g_free(def); g_free(defcmd); g_object_unref(p);
}
static void pg_sound(GtkWidget *b) {
  pa_device(b, "sinks", "sink", "Output");
  pa_device(b, "sources", "source", "Input");
  JsonParser *p;
  JsonArray *a = pa_list("sink-inputs", &p);
  section(b, "App volume");
  int n = 0;
  for (guint i = 0; a && i < json_array_get_length(a); i++) {
    JsonObject *o = json_array_get_object_element(a, i);
    JsonObject *pr = json_object_has_member(o, "properties") ? json_object_get_object_member(o, "properties") : NULL;
    const char *app = pr && json_object_has_member(pr, "application.name") ? json_object_get_string_member(pr, "application.name") : "App";
    char *t = g_strdup_printf("set-sink-input-volume %" G_GINT64_FORMAT, json_object_get_int_member(o, "index"));
    row(b, app, NULL, vol_scale(pa_vol(o), t));
    g_free(t);
    n++;
  }
  if (!n) text_row(b, "No apps are playing sound right now.");
  g_object_unref(p);
  section(b, "Related settings");
  g_autofree char *mixer = g_find_program_in_path("pavucontrol");
  if (mixer) {
    GtkWidget *more = gtk_button_new_with_label("Open");
    g_signal_connect_swapped(more, "clicked", G_CALLBACK(run), "pavucontrol");
    row(b, "More sound options", "Every device and app, profiles and ports", more);
  }
  GtkWidget *rf = gtk_button_new_with_label("Refresh");
  g_signal_connect_swapped(rf, "clicked", G_CALLBACK(page_refresh), b);
  row(b, "Update this page", "After plugging in headphones or opening an app", rf);
}

/* ----- Red ----- */
static char **nm_fields(const char *line) { /* nmcli -t: separado por ':' y '\:' dentro del texto */
  GPtrArray *f = g_ptr_array_new();
  GString *cur = g_string_new("");
  for (const char *c = line; *c; c++) {
    if (*c == '\\' && c[1]) { g_string_append_c(cur, *++c); continue; }
    if (*c == ':') { g_ptr_array_add(f, g_string_free(cur, FALSE)); cur = g_string_new(""); continue; }
    g_string_append_c(cur, *c);
  }
  g_ptr_array_add(f, g_string_free(cur, FALSE));
  g_ptr_array_add(f, NULL);
  return (char **)g_ptr_array_free(f, FALSE);
}
static void wifi_connect(GtkButton *btn, gpointer box) {
  const char *ssid = g_object_get_data(G_OBJECT(btn), "ssid");
  gboolean known = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "known")), sec = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "sec"));
  char *q = g_shell_quote(ssid), *cmd = NULL;
  if (known) cmd = g_strdup_printf("nmcli connection up id %s", q);
  else if (!sec) cmd = g_strdup_printf("nmcli device wifi connect %s", q);
  else {
    GtkWidget *d = gtk_dialog_new_with_buttons("Connect", GTK_WINDOW(main_win), GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL, "Connect", GTK_RESPONSE_OK, NULL);
    GtkWidget *ca = gtk_dialog_get_content_area(GTK_DIALOG(d)), *e = gtk_entry_new();
    char *t = g_strdup_printf("Enter the network security key for \"%s\"", ssid);
    GtkWidget *l = gtk_label_new(t);
    g_free(t);
    gtk_entry_set_visibility(GTK_ENTRY(e), FALSE);
    gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_container_set_border_width(GTK_CONTAINER(ca), 16);
    gtk_box_set_spacing(GTK_BOX(ca), 10);
    gtk_container_add(GTK_CONTAINER(ca), l);
    gtk_container_add(GTK_CONTAINER(ca), e);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK && *gtk_entry_get_text(GTK_ENTRY(e))) {
      char *pw = g_shell_quote(gtk_entry_get_text(GTK_ENTRY(e)));
      cmd = g_strdup_printf("nmcli device wifi connect %s password %s", q, pw);
      g_free(pw);
    }
    gtk_widget_destroy(d);
  }
  if (cmd) { gtk_widget_set_sensitive(GTK_WIDGET(btn), FALSE); gtk_button_set_label(btn, "Connecting…"); sh_async(cmd, box); }
  g_free(q); g_free(cmd);
}
static void pg_network(GtkWidget *b) {
  g_autofree char *connectivity = sh_out("LC_ALL=C nmcli -t -f CONNECTIVITY general status");
  if (!strcmp(g_strstrip(connectivity), "portal") || !strcmp(connectivity, "limited")) {
    GtkWidget *login = gtk_button_new_with_label("Open browser");
    g_signal_connect(login, "clicked", G_CALLBACK(open_uri), "http://example.com/");
    row(b, "Network sign-in", "Open an HTTP page so the network can show its sign-in screen.", login);
  }
  char *radio = g_strstrip(sh_out("LC_ALL=C nmcli radio wifi"));
  if (!*radio) { text_row(b, "NetworkManager is not running."); g_free(radio); return; }
  gboolean on = !strcmp(radio, "enabled");
  g_free(radio);
  section(b, "Status");
  char *act = sh_out("nmcli -t -f NAME,TYPE connection show --active");
  char **ln = g_strsplit(act, "\n", -1);
  int n = 0;
  for (char **l = ln; *l; l++) {
    char **f = nm_fields(*l);
    if (f[0] && f[1] && *f[0] && !strstr(f[1], "loopback") && !strstr(f[1], "bridge") && !strstr(f[1], "tun")) {
      gboolean wifi = strstr(f[1], "wireless") != NULL;
      char *q = g_shell_quote(f[0]), *dn = g_strdup_printf("nmcli connection down id %s", q);
      row(b, f[0], wifi ? "Connected · Wi-Fi" : "Connected · Ethernet", cmd_btn("Disconnect", dn, "Disconnecting…", b));
      g_free(dn); g_free(q);
      n++;
    }
    g_strfreev(f);
  }
  if (!n) text_row(b, "You're not connected to any network.");
  g_strfreev(ln); g_free(act);
  section(b, "Wi-Fi");
  g_autofree char *types = sh_out("LC_ALL=C nmcli -t -f TYPE device status");
  if (!g_str_has_prefix(types, "wifi\n") && !strstr(types, "\nwifi\n")) { text_row(b, "No Wi-Fi adapter detected."); return; }
  cmd_switch(b, "Wi-Fi", NULL, on, "nmcli radio wifi on", "nmcli radio wifi off", FALSE);
  if (!on) return;
  char *saved = sh_out("nmcli -t -f NAME,TYPE connection show");
  GString *known = g_string_new("\n");
  ln = g_strsplit(saved, "\n", -1);
  for (char **l = ln; *l; l++) { char **f = nm_fields(*l); if (f[0] && f[1] && strstr(f[1], "wireless")) g_string_append_printf(known, "%s\n", f[0]); g_strfreev(f); }
  g_strfreev(ln); g_free(saved);
  row(b, "Available networks", NULL, cmd_btn("Refresh", "nmcli device wifi rescan; sleep 3", "Searching…", b));
  char *list = sh_out("nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY device wifi list --rescan no");
  ln = g_strsplit(list, "\n", -1);
  GString *seen = g_string_new("\n");
  n = 0;
  for (char **l = ln; *l && n < 15; l++) {
    char **f = nm_fields(*l);
    if (f[0] && f[1] && f[2] && f[3] && *f[1]) {
      char *k = g_strdup_printf("\n%s\n", f[1]);
      if (!strstr(seen->str, k)) {
        g_string_append_printf(seen, "%s\n", f[1]);
        gboolean use = !strcmp(f[0], "*"), sec = *f[3] && strcmp(f[3], "--"), kn = strstr(known->str, k) != NULL;
        char *sub = g_strdup_printf("%s%s · Signal %s%%", use ? "Connected · " : "", sec ? "Secured" : "Open", f[2]);
        GtkWidget *w;
        if (use) w = gtk_label_new("");
        else {
          w = gtk_button_new_with_label("Connect");
          g_object_set_data_full(G_OBJECT(w), "ssid", g_strdup(f[1]), g_free);
          g_object_set_data(G_OBJECT(w), "known", GINT_TO_POINTER(kn));
          g_object_set_data(G_OBJECT(w), "sec", GINT_TO_POINTER(sec));
          g_signal_connect(w, "clicked", G_CALLBACK(wifi_connect), b);
        }
        row(b, f[1], sub, w);
        g_free(sub);
        n++;
      }
      g_free(k);
    }
    g_strfreev(f);
  }
  if (!n) text_row(b, "No networks found.");
  g_strfreev(ln); g_free(list); g_string_free(seen, TRUE);
  section(b, "Known networks");
  ln = g_strsplit(known->str, "\n", -1);
  n = 0;
  for (char **l = ln; *l; l++) {
    if (!**l) continue;
    char *q = g_shell_quote(*l), *c = g_strdup_printf("nmcli connection delete id %s", q);
    row(b, *l, NULL, cmd_btn("Forget", c, "Forgetting…", b));
    g_free(q); g_free(c);
    n++;
  }
  if (!n) text_row(b, "No saved networks.");
  g_strfreev(ln); g_string_free(known, TRUE);
}

/* ----- Fecha y hora ----- */
static void on_tz(GtkComboBox *c, gpointer box) {
  const char *tz = gtk_combo_box_get_active_id(c);
  if (!tz) return;
  char *q = g_shell_quote(tz), *cmd = g_strdup_printf("timedatectl set-timezone %s", q);
  sh_admin(cmd, box);
  g_free(q); g_free(cmd);
}
static void pg_datetime(GtkWidget *b) {
  GDateTime *now = g_date_time_new_now_local();
  char *t = g_date_time_format(now, sget("bar", "clock_24h", "false")[0] == 't' ? "%A, %B %-d, %Y   %H:%M" : "%A, %B %-d, %Y   %-I:%M %p");
  section(b, "Current date and time");
  text_row(b, t);
  g_free(t); g_date_time_unref(now);
  char *ntp = g_strstrip(sh_out("timedatectl show -p NTP --value"));
  cmd_switch(b, "Set time automatically", "Uses an internet time server", !strcmp(ntp, "yes"), "timedatectl set-ntp true", "timedatectl set-ntp false", TRUE);
  g_free(ntp);
  char *cur = g_strstrip(sh_out("timedatectl show -p Timezone --value")), *all = sh_out("timedatectl list-timezones");
  GtkWidget *c = gtk_combo_box_text_new();
  char **ln = g_strsplit(all, "\n", -1);
  for (char **l = ln; *l; l++) if (**l) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), *l, *l);
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur);
  g_signal_connect(c, "changed", G_CALLBACK(on_tz), b);
  row(b, "Time zone", "Asks for your password", c);
  g_strfreev(ln); g_free(all); g_free(cur);
  section(b, "Formats");
  sw(b, "24-hour clock", NULL, "bar", "clock_24h", FALSE, FALSE);
  sw(b, "Show the date on the taskbar", NULL, "bar", "show_date", TRUE, FALSE);
}

static void pg_about(GtkWidget *b) {
  char *mt = memory_text();
  GtkWidget *ml = gtk_label_new(mt);
  g_free(mt);
  gtk_label_set_xalign(GTK_LABEL(ml), 0);
  row(b, "Memory", NULL, ml);
  /* version y actualizar (labwsex update en una terminal) */
  char *vf = g_build_filename(g_get_user_config_dir(), "labwc", "VERSION", NULL), *vt = NULL;
  if (g_file_get_contents(vf, &vt, NULL, NULL)) g_strstrip(vt);
  g_free(vf);
  button(b, "Version", vt && *vt ? vt : "Unknown", "Check for updates", G_CALLBACK(update_now));
  g_free(vt);
  g_autofree char *journal = g_build_filename(g_get_user_data_dir(), "labwc-ligero", "previous.json", NULL);
  GtkWidget *undo = button(b, "Previous installation", "Restore desktop files, then sign out", "Undo installation", G_CALLBACK(rollback_files));
  gtk_widget_set_sensitive(undo, g_file_test(journal, G_FILE_TEST_IS_REGULAR));
  GtkWidget *choice = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(choice), "All settings");
  g_auto(GStrv) groups = g_key_file_get_groups(kf, NULL);
  for (int i = 0; groups[i]; i++)
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(choice), groups[i]);
  gtk_combo_box_set_active(GTK_COMBO_BOX(choice), 0);
  row(b, "Reset category", "Choose which saved preferences to reset", choice);
  GtkWidget *rb = gtk_button_new_with_label("Restore defaults");
  g_object_set_data(G_OBJECT(rb), "choice", choice);
  g_signal_connect(rb, "clicked", G_CALLBACK(reset), main_win);
  row(b, "Restore defaults", "Applies to the selection above", rb);
}

/* ---------- inicio y categorias (Configuracion de Windows 10) ---------- */
typedef struct { const char *name, *icon; } PageInfo;
typedef struct { const char *name, *desc, *icon; PageInfo pg[6]; } Cat;
static const Cat CATS[] = {
  {"System", "", "computer-symbolic",
   {{"Display", "video-display-symbolic"}, {"Sound", "audio-volume-high-symbolic"}, {"Notifications", "preferences-system-notifications-symbolic"},
    {"Power", "system-shutdown-symbolic"}, {"Clipboard", "edit-paste-symbolic"}, {"About", "help-about-symbolic"}}},
  {"Devices", "", "input-keyboard-symbolic",
   {{"Bluetooth", "bluetooth-active-symbolic"}, {"Keyboard & mouse", "input-mouse-symbolic"}, {"Shortcuts", "preferences-desktop-keyboard-shortcuts-symbolic"}, {"Printers", "printer-symbolic"}}},
  {"Network & Internet", "", "network-wireless-symbolic", {{"Network", "network-wireless-symbolic"}}},
  {"Personalization", "", "preferences-desktop-wallpaper-symbolic",
   {{"Personalization", "preferences-desktop-wallpaper-symbolic"}, {"Taskbar", "focus-windows-symbolic"}, {"Start menu", "view-app-grid-symbolic"}}},
  {"Apps", "", "preferences-desktop-apps-symbolic", {{"Default apps", "application-x-executable-symbolic"}, {"Startup apps", "system-run-symbolic"}}},
  {"Time & Language", "", "preferences-system-time-symbolic", {{"Date & time", "preferences-system-time-symbolic"}}},
};
#define NCATS (int)(sizeof CATS / sizeof *CATS)
/* palabras para el buscador del inicio */
static const char *const FIND[][2] = {
    {"Startup apps", "login sign in startup authentication polkit admin inicio"},
    {"Printers", "printer cups print queue impresora"},
    {"Display", "screen screenshot capture folder text size font monitor resolution scale refresh night brightness pantalla"},
    {"Power", "sleep battery screen lock hibernate suspend energia"},
    {"Notifications", "do not disturb alerts avisos"},
    {"Clipboard", "copy paste history portapapeles"},
    {"About", "version memory system update"},
    {"Keyboard & mouse", "touchpad layout language speed scroll teclado raton"},
    {"Shortcuts", "keys hotkeys atajos"},
    {"Personalization", "background wallpaper colors accent theme icons cursor lock fondo"},
    {"Taskbar",
     "bar window thumbnails previews clock tray icons bluetooth battery barra ram cpu memory network temperature ghz speed meter monitor temperatura"},
    {"Start menu", "start apps pinned inicio"},
    {"Default apps", "browser files editor video music aplicaciones predeterminadas"},
    {"Sound", "audio volume speakers headphones microphone output input sonido volumen audifonos microfono"},
    {"Bluetooth", "devices pair headphones mouse audifonos emparejar dispositivos"},
    {"Network", "wifi wi-fi internet wireless ethernet password red contrasena"},
    {"Date & time", "clock time zone ntp hora fecha zona reloj"},
};
static GtkStack *pages;
static GtkListBox *side;
static char *query; /* lo escrito en el buscador (minusculas) */
/* Iconos simbolicos con nanosvg, igual que la barra: el cargador de GTK (glycin) abre procesos aparte y suma ~5 MB */
typedef struct { char *path; int px, scale; cairo_surface_t *mask; } Sym;
static void sym_free(gpointer p, GClosure *k) { Sym *m = p; g_free(m->path); if (m->mask) cairo_surface_destroy(m->mask); g_free(m); }
static gboolean sym_draw(GtkWidget *w, cairo_t *cr, gpointer u) {
  Sym *m = u;
  int s = gtk_widget_get_scale_factor(w), n = m->px * s;
  if (!m->mask || m->scale != s) {
    if (m->mask) cairo_surface_destroy(m->mask);
    m->mask = cairo_image_surface_create(CAIRO_FORMAT_A8, n, n);
    m->scale = s;
    NSVGimage *img = nsvgParseFromFile(m->path, "px", 96);
    NSVGrasterizer *r = nsvgCreateRasterizer();
    guchar *rgba = g_malloc0((gsize)n * n * 4), *a = cairo_image_surface_get_data(m->mask);
    int st = cairo_image_surface_get_stride(m->mask);
    if (img && r && img->width > 0 && img->height > 0) nsvgRasterize(r, img, 0, 0, n / MAX(img->width, img->height), rgba, n, n, n * 4);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) a[y * st + x] = rgba[(y * n + x) * 4 + 3];
    cairo_surface_mark_dirty(m->mask);
    cairo_surface_set_device_scale(m->mask, s, s);
    g_free(rgba);
    if (r) nsvgDeleteRasterizer(r);
    if (img) nsvgDelete(img);
  }
  GdkRGBA c;
  GtkStyleContext *sc = gtk_widget_get_style_context(w);
  gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &c);
  gdk_cairo_set_source_rgba(cr, &c);
  cairo_mask_surface(cr, m->mask, (gtk_widget_get_allocated_width(w) - m->px) / 2, (gtk_widget_get_allocated_height(w) - m->px) / 2);
  return TRUE;
}
static GtkWidget *icon_image(const char *icon, int px) {
  g_autoptr(GtkIconInfo) info = g_str_has_suffix(icon, "-symbolic")
    ? gtk_icon_theme_lookup_icon(gtk_icon_theme_get_default(), icon, px, GTK_ICON_LOOKUP_FORCE_SVG) : NULL;
  const char *path = info ? gtk_icon_info_get_filename(info) : NULL;
  if (path && g_str_has_suffix(path, ".svg") && g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
    Sym *m = g_new0(Sym, 1);
    m->path = g_strdup(path);
    m->px = px;
    GtkWidget *w = gtk_drawing_area_new();
    gtk_widget_set_size_request(w, px, px);
    g_signal_connect_data(w, "draw", G_CALLBACK(sym_draw), m, sym_free, 0);
    return w;
  }
  GtkWidget *im = gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);
  gtk_image_set_pixel_size(GTK_IMAGE(im), px);
  return im;
}
static GtkWidget *icon_label(const char *icon, const char *text, int px) {
  GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
  GtkWidget *im = icon_image(icon, px);
  GtkWidget *l = gtk_label_new(text);
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_box_pack_start(GTK_BOX(b), im, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(b), l, TRUE, TRUE, 0);
  return b;
}
static gboolean page_matches(const char *name) {
  if (!query || !*query) return TRUE;
  char *n = g_utf8_casefold(name, -1);
  GString *hay = g_string_new(n);
  gboolean ok = TRUE;
  g_free(n);
  for (size_t i = 0; i < G_N_ELEMENTS(FIND); i++)
    if (!strcmp(FIND[i][0], name)) {
      char *kw = g_utf8_casefold(FIND[i][1], -1);
      g_string_append_c(hay, ' ');
      g_string_append(hay, kw);
      g_free(kw);
    }
  g_auto(GStrv) words = g_strsplit_set(query, " \t", -1);
  for (int i = 0; words[i]; i++)
    if (!strstr(hay->str, words[i])) ok = FALSE;
  g_string_free(hay, TRUE);
  return ok;
}
/* al buscar solo quedan las paginas que coinciden (sin los titulos de categoria) */
static gboolean side_filter(GtkListBoxRow *r, gpointer u) {
  const char *p = g_object_get_data(G_OBJECT(r), "page");
  return p ? page_matches(p) : !query || !*query;
}
static void select_page(const char *name) {
  for (int i = 0;; i++) {
    GtkListBoxRow *r = gtk_list_box_get_row_at_index(side, i);
    if (!r) break;
    const char *p = g_object_get_data(G_OBJECT(r), "page");
    if (p && !strcmp(p, name)) { gtk_list_box_select_row(side, r); break; }
  }
}
static void open_page(const char *name) {
  if (!gtk_stack_get_child_by_name(pages, name)) return;
  gtk_stack_set_visible_child_name(pages, name);
  build_visible(pages);
  select_page(name);
}
static void side_pick(GtkListBox *lb, GtkListBoxRow *r, gpointer u) {
  const char *p = r ? g_object_get_data(G_OBJECT(r), "page") : NULL;
  if (p) open_page(p);
}
static void search_changed(GtkSearchEntry *e, gpointer u) {
  g_free(query);
  query = g_utf8_casefold(gtk_entry_get_text(GTK_ENTRY(e)), -1);
  gtk_list_box_invalidate_filter(side);
}
static void search_go(GtkEntry *e, gpointer u) { /* Enter: la primera que coincide */
  for (int i = 0;; i++) {
    GtkListBoxRow *r = gtk_list_box_get_row_at_index(side, i);
    if (!r) break;
    const char *p = g_object_get_data(G_OBJECT(r), "page");
    if (p && page_matches(p)) { open_page(p); break; }
  }
}
static gboolean find_setting(GtkWidget *win, GdkEventKey *event, gpointer search) {
  if ((event->state & GDK_CONTROL_MASK) && event->keyval == GDK_KEY_f) {
    gtk_widget_grab_focus(search);
    gtk_editable_select_region(GTK_EDITABLE(search), 0, -1);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_Escape && gtk_widget_has_focus(search)) {
    gtk_entry_set_text(GTK_ENTRY(search), "");
    gtk_widget_grab_focus(GTK_WIDGET(side));
    return TRUE;
  }
  return FALSE;
}
static GtkWidget *side_build(void) {
  GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_style_context_add_class(gtk_widget_get_style_context(v), "nav");
  gtk_widget_set_size_request(v, 250, -1);
  GtkWidget *e = gtk_search_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(e), "Find a setting (Ctrl+F)");
  g_signal_connect(main_win, "key-press-event", G_CALLBACK(find_setting), e);
  gtk_widget_set_margin_start(e, 14); gtk_widget_set_margin_end(e, 14);
  gtk_widget_set_margin_top(e, 14); gtk_widget_set_margin_bottom(e, 6);
  g_signal_connect(e, "search-changed", G_CALLBACK(search_changed), NULL);
  g_signal_connect(e, "activate", G_CALLBACK(search_go), NULL);
  gtk_box_pack_start(GTK_BOX(v), e, FALSE, FALSE, 0);
  side = GTK_LIST_BOX(gtk_list_box_new());
  gtk_list_box_set_filter_func(side, side_filter, NULL, NULL);
  g_signal_connect(side, "row-activated", G_CALLBACK(side_pick), NULL);
  for (int c = 0; c < NCATS; c++) {
    GtkWidget *hd = gtk_label_new(CATS[c].name), *r = gtk_list_box_row_new();
    gtk_label_set_xalign(GTK_LABEL(hd), 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(hd), "navhead");
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(r), FALSE);
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(r), FALSE);
    gtk_container_add(GTK_CONTAINER(r), hd);
    gtk_list_box_insert(side, r, -1);
    for (int i = 0; i < 6 && CATS[c].pg[i].name; i++) {
      r = gtk_list_box_row_new();
      gtk_container_add(GTK_CONTAINER(r), icon_label(CATS[c].pg[i].icon, CATS[c].pg[i].name, 16));
      g_object_set_data(G_OBJECT(r), "page", (gpointer)CATS[c].pg[i].name);
      gtk_list_box_insert(side, r, -1);
    }
  }
  GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_container_add(GTK_CONTAINER(sc), GTK_WIDGET(side));
  gtk_box_pack_start(GTK_BOX(v), sc, TRUE, TRUE, 0);
  return v;
}

/* Run only on demand. Match both the original path and the file identity.
 * Never restore an older duplicate or replace a newly created destination. */
static int restore_files(int argc, char **argv) {
  g_autofree char *root = g_build_filename(g_get_user_data_dir(), "Trash", NULL);
  g_autofree char *files = g_build_filename(root, "files", NULL);
  g_autoptr(GDir) dir = g_dir_open(files, 0, NULL);
  if (!dir) return 1;
  g_autoptr(GHashTable) wanted = g_hash_table_new(g_str_hash, g_str_equal);
  g_autoptr(GHashTable) ids = g_hash_table_new(g_str_hash, g_str_equal);
  for (int i = 2; i + 1 < argc; i += 2) {
    g_hash_table_insert(wanted, argv[i], argv[i + 1]);
    g_hash_table_add(ids, argv[i + 1]);
  }
  const char *name;
  while (g_hash_table_size(wanted) && (name = g_dir_read_name(dir))) {
    g_autofree char *src = g_build_filename(files, name, NULL);
    struct stat st;
    if (lstat(src, &st)) continue;
    char id[64];
    g_snprintf(id, sizeof id, "%llu-%llu", (unsigned long long)st.st_dev, (unsigned long long)st.st_ino);
    if (!g_hash_table_contains(ids, id)) continue;
    g_autofree char *base = g_strconcat(name, ".trashinfo", NULL);
    g_autofree char *info = g_build_filename(root, "info", base, NULL);
    g_autoptr(GKeyFile) key = g_key_file_new();
    if (!g_key_file_load_from_file(key, info, G_KEY_FILE_NONE, NULL)) continue;
    g_autofree char *encoded = g_key_file_get_value(key, "Trash Info", "Path", NULL);
    g_autofree char *path = encoded ? g_uri_unescape_string(encoded, NULL) : NULL;
    if (!path || g_strcmp0(id, g_hash_table_lookup(wanted, path))) continue;
    if (renameat2(AT_FDCWD, src, AT_FDCWD, path, RENAME_NOREPLACE) == 0) {
      g_unlink(info);
      g_hash_table_remove(wanted, path);
    }
  }
  return g_hash_table_size(wanted) != 0;
}

static int confirm_empty(void) {
  GtkWidget *d = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
      GTK_BUTTONS_NONE, "Permanently delete all items in the Recycle Bin?");
  gtk_window_set_title(GTK_WINDOW(d), "Empty Recycle Bin");
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "This cannot be undone.");
  gtk_dialog_add_buttons(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL, "_Empty Recycle Bin", GTK_RESPONSE_ACCEPT, NULL);
  gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
  int answer = gtk_dialog_run(GTK_DIALOG(d));
  gtk_widget_destroy(d);
  if (answer != GTK_RESPONSE_ACCEPT) return 0;
  execlp("gio", "gio", "trash", "--empty", (char *)NULL);
  return 1;
}

/* One bounded, breadth-first search. Never enumerate hidden or linked trees. */
static int find_local(const char *term) {
  if (!g_utf8_validate(term, -1, NULL) || g_utf8_strlen(term, -1) < 2) return 0;
  g_autofree char *needle = g_utf8_casefold(term, -1);
  const char *home = g_get_home_dir();
  GQueue queue = G_QUEUE_INIT;
  g_autoptr(GHashTable) seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  g_queue_push_tail(&queue, g_strdup(home));
  for (int i = 0; i < G_USER_N_DIRECTORIES; i++) {
    const char *dir = g_get_user_special_dir(i);
    if (dir && strcmp(dir, "/")) g_queue_push_tail(&queue, g_strdup(dir));
  }
  static const char *const common[] = {"Desktop", "Documents", "Downloads", "Pictures", "Music", "Videos"}; /* sin user-dirs.dirs */
  for (guint i = 0; i < G_N_ELEMENTS(common); i++) g_queue_push_tail(&queue, g_build_filename(home, common[i], NULL));
  gint64 end = g_get_monotonic_time() + 350000;
  int count = 0, budget = 16000, bytes = 0;
  while (!g_queue_is_empty(&queue) && budget > 0 && count < 48 && bytes < 6000 && g_get_monotonic_time() < end) {
    g_autofree char *dir = g_queue_pop_head(&queue);
    if (!g_hash_table_add(seen, g_strdup(dir)) || g_file_test(dir, G_FILE_TEST_IS_SYMLINK)) continue;
    g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
    if (!d) continue;
    const char *name;
    while (budget > 0 && count < 48 && bytes < 6000 && g_get_monotonic_time() < end && (name = g_dir_read_name(d))) {
      budget--;
      if (*name == '.' || !g_utf8_validate(name, -1, NULL)) continue;
      g_autofree char *path = g_build_filename(dir, name, NULL);
      if (strlen(path) > 1024 || strpbrk(path, "\n\r\t") || g_file_test(path, G_FILE_TEST_IS_SYMLINK)) continue;
      gboolean folder = g_file_test(path, G_FILE_TEST_IS_DIR);
      if (folder && queue.length < 1024 && strcmp(dir, home) && strcmp(name, "node_modules")) g_queue_push_tail(&queue, g_strdup(path));
      g_autofree char *fold = g_utf8_casefold(name, -1);
      if (strstr(fold, needle) && (folder || g_file_test(path, G_FILE_TEST_IS_REGULAR))) {
        bytes += printf("%c%s\n", folder ? 'D' : 'F', path);
        count++;
      }
    }
  }
  g_queue_clear_full(&queue, g_free);
  return 0;
}

static void remember_size(GtkWidget *win, gpointer data) {
  if (gtk_window_is_maximized(GTK_WINDOW(win))) return;
  int w, h;
  gtk_window_get_size(GTK_WINDOW(win), &w, &h);
  g_autofree char *path = g_build_filename(cfg, "settings-size", NULL);
  g_autofree char *size = g_strdup_printf("%d %d", w, h);
  g_file_set_contents(path, size, -1, NULL);
}
static void choose_page(GtkButton *button, gpointer data) {
  g_autofree char *self = g_file_read_link("/proc/self/exe", NULL);
  const char *v[] = {self, data, NULL};
  g_spawn_async(NULL, (char **)v, NULL, 0, NULL, NULL, NULL, NULL);
}
static void welcome(void) {
  g_autofree char *pending = g_build_filename(g_get_user_data_dir(), "labwc-ligero", "welcome-pending", NULL);
  const char *pages[] = {"Keyboard & mouse", "Display", "Default apps", "Shortcuts"};
  GtkWidget *d = gtk_dialog_new_with_buttons("Welcome to labwsex", NULL, 0, "Skip", GTK_RESPONSE_CANCEL, "Done", GTK_RESPONSE_OK, NULL);
  GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(d));
  gtk_container_set_border_width(GTK_CONTAINER(box), 20);
  gtk_box_set_spacing(GTK_BOX(box), 12);
  gtk_box_pack_start(GTK_BOX(box), gtk_label_new("Press Win and type to search. Win + I opens Settings."), FALSE, FALSE, 0);
  for (int i = 0; i < 4; i++) {
    GtkWidget *btn = gtk_button_new_with_label(i == 1 ? "Display, resolution and text size" : pages[i]);
    gtk_box_pack_start(GTK_BOX(box), btn, FALSE, FALSE, 0);
    g_signal_connect(btn, "clicked", G_CALLBACK(choose_page), (gpointer)pages[i]);
  }
  const char *tools[] = {"thunar", "gio", "grim", "wl-copy", "wlr-randr", "pactl", "nmcli", "bluetoothctl"};
  GString *missing = g_string_new("");
  for (size_t i = 0; i < G_N_ELEMENTS(tools); i++) {
    g_autofree char *path = g_find_program_in_path(tools[i]);
    if (!path) g_string_append_printf(missing, "%s%s", missing->len ? ", " : "Missing tools — ", tools[i]);
  }
  if (missing->len) {
    GtkWidget *msg = gtk_label_new(missing->str);
    gtk_label_set_line_wrap(GTK_LABEL(msg), TRUE);
    gtk_box_pack_start(GTK_BOX(box), msg, FALSE, FALSE, 0);
  }
  g_string_free(missing, TRUE);
  gtk_widget_show_all(d);
  gtk_dialog_run(GTK_DIALOG(d));
  gtk_widget_destroy(d);
  g_unlink(pending);
}

int main(int argc, char **argv) {
  if (argc == 3 && !strcmp(argv[1], "--find")) return find_local(argv[2]);
  if (argc >= 4 && !strcmp(argv[1], "--restore-trash")) return restore_files(argc, argv);
  if (argc > 2 && !strcmp(argv[1], "keys")) return keys_apply(argv[2]); /* lo llama apply, sin ventana */
  if (argc > 4 && !strcmp(argv[1], "dim")) return dim_image(argv[2], argv[3], atoi(argv[4]));
  if (argc == 2 && !strcmp(argv[1], "--startup")) {
    g_autofree char *ini = g_build_filename(g_get_user_config_dir(), "labwc", "settings.ini", NULL);
    kf = g_key_file_new();
    if (g_key_file_load_from_file(kf, ini, G_KEY_FILE_NONE, NULL)) start_session_apps();
    g_key_file_free(kf);
    return 0;
  }
  g_set_prgname("labwc-settings");
  gtk_init(&argc, &argv);
  if (argc == 2 && !strcmp(argv[1], "--welcome")) {
    welcome();
    return 0;
  }
  if (argc == 2 && !strcmp(argv[1], "--empty-trash")) return confirm_empty();
  if (argc > 1 && !strcmp(argv[1], "share")) { /* lo llama el portal de captura de pantalla */
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);
    kf = g_key_file_new();
    char *ini = g_build_filename(g_get_user_config_dir(), "labwc", "settings.ini", NULL);
    g_key_file_load_from_file(kf, ini, G_KEY_FILE_NONE, NULL);
    g_free(ini);
    theme_load();
    share_dialog();
    return 0;
  }
  if (argc > 1 && !strcmp(argv[1], "wallpaper")) { /* solo el selector de fondo (menu del escritorio) */
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);
    cfg = g_build_filename(g_get_user_config_dir(), "labwc", NULL);
    kf = g_key_file_new();
    char *ini = g_build_filename(cfg, "settings.ini", NULL);
    g_key_file_load_from_file(kf, ini, G_KEY_FILE_NONE, NULL);
    g_free(ini);
    theme_load();
    wallpaper_dialog();
    return 0;
  }
  cfg = g_build_filename(g_get_user_config_dir(), "labwc", NULL);
  ini_path = g_build_filename(cfg, "settings.ini", NULL);
  kf = g_key_file_new();
  g_autoptr(GError) load_error = NULL;
  if (!g_key_file_load_from_file(kf, ini_path, G_KEY_FILE_KEEP_COMMENTS, &load_error) && !g_error_matches(load_error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
    g_autofree char *bak = g_strconcat(ini_path, ".bak", NULL);
    g_key_file_free(kf);
    kf = g_key_file_new();
    gboolean valid = g_key_file_load_from_file(kf, bak, G_KEY_FILE_KEEP_COMMENTS, NULL);
    GtkWidget *msg = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK_CANCEL, "Cannot read settings. Use %s?",
                                            valid ? "the last backup" : "defaults");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(msg), "%s", load_error->message);
    int r = gtk_dialog_run(GTK_DIALOG(msg));
    gtk_widget_destroy(msg);
    if (r != GTK_RESPONSE_OK) return 1;
    g_autofree char *copy = g_strdup_printf("%s.damaged-%" G_GINT64_FORMAT, ini_path, g_get_real_time());
    if (g_rename(ini_path, copy) != 0) return 1;
    if (!valid) {
      g_key_file_free(kf);
      kf = g_key_file_new();
      g_key_file_set_string(kf, "appearance", "accent", "#0078d4");
    }
    do_save(NULL);
  }
  g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);

  theme_load();

  GtkWidget *win = main_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(win), "Settings");
  /* sin icono propio: en Wayland no se usa y GTK lo cargaria en cinco tamanos */
  GdkMonitor *monitor = gdk_display_get_monitor(gdk_display_get_default(), 0);
  GdkRectangle area = {0, 0, 960, 700};
  if (monitor) gdk_monitor_get_workarea(monitor, &area);
  g_autofree char *size_path = g_build_filename(cfg, "settings-size", NULL), *size = NULL;
  int w = 900, saved_height = 620;
  if (g_file_get_contents(size_path, &size, NULL, NULL)) {
    int sw, sh;
    if (sscanf(size, "%5d %5d", &sw, &sh) == 2 && sw >= 480 && sh >= 320) {
      w = sw;
      saved_height = sh;
    }
  }
  gtk_window_set_default_size(GTK_WINDOW(win), MIN(w, MAX(1, area.width - 32)), MIN(saved_height, MAX(1, area.height - 64)));
  g_signal_connect(win, "destroy", G_CALLBACK(remember_size), NULL);
  g_signal_connect(win, "destroy", G_CALLBACK(gtk_main_quit), NULL);
  /* como Configuracion de Windows 10: a la izquierda el buscador y todas las paginas, agrupadas por categoria */
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *stack = gtk_stack_new();
  gtk_stack_set_transition_type(GTK_STACK(stack), GTK_STACK_TRANSITION_TYPE_NONE);
  gtk_stack_set_homogeneous(GTK_STACK(stack), FALSE);
  gtk_box_pack_start(GTK_BOX(h), side_build(), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), stack, TRUE, TRUE, 0);
  gtk_container_add(GTK_CONTAINER(win), h);
  GtkStack *st = pages = GTK_STACK(stack);

  page(st, "Personalization", "Personalization", pg_personalization);
  page(st, "Taskbar", "Taskbar", pg_taskbar);
  page(st, "Keyboard & mouse", "Keyboard & mouse", pg_keyboard___mouse);
  page(st, "Shortcuts", "Shortcuts", pg_shortcuts);
  page(st, "Start menu", "Start menu", pg_start_menu);
  page(st, "Power", "Power", pg_power);
  page(st, "Display", "Display", pg_display);
  page(st, "Notifications", "Notifications", pg_notifications);
  page(st, "Clipboard", "Clipboard", pg_clipboard);
  page(st, "Startup apps", "Startup apps", pg_startup);
  page(st, "Printers", "Printers", pg_printers);
  page(st, "Default apps", "Default apps", pg_default_apps);
  page(st, "About", "About", pg_about);
  page(st, "Bluetooth", "Bluetooth & other devices", pg_bluetooth);
  page(st, "Sound", "Sound", pg_sound);
  page(st, "Network", "Network & Internet", pg_network);
  page(st, "Date & time", "Date & time", pg_datetime);

  gtk_widget_show_all(win);
  open_page(argc > 1 && gtk_stack_get_child_by_name(st, argv[1]) ? argv[1] : "Display"); /* labwc-settings Taskbar */
  g_signal_connect(st, "notify::visible-child", G_CALLBACK(on_page), NULL);
  gtk_main();
  if (save_id) { g_source_remove(save_id); do_save(NULL); } /* guardar lo pendiente al cerrar */
  return 0;
}
