/* settings/start_button.c: texto e icono del boton de Inicio */
#include "settings/settings.h"

static void on_start_text(GtkEntry *e, gpointer u) {
  g_key_file_set_string(cfg_file, "bar", "start_text", gtk_entry_get_text(e));
  cfg_changed(FALSE);
}
static void on_start_icon(GtkEntry *e, gpointer u) {
  g_key_file_set_string(cfg_file, "bar", "start_icon", gtk_entry_get_text(e));
  cfg_changed(FALSE);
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
void start_button(GtkWidget *b) {
  GtkWidget *t = gtk_entry_new();
  char *v = g_key_file_get_string(cfg_file, "bar", "start_text", NULL); /* vacio = sin texto */
  gtk_entry_set_text(GTK_ENTRY(t), v ? v : "Start");
  g_free(v);
  gtk_entry_set_placeholder_text(GTK_ENTRY(t), "No text");
  gtk_entry_set_width_chars(GTK_ENTRY(t), 14);
  g_signal_connect(t, "changed", G_CALLBACK(on_start_text), NULL);
  ui_row(b, "Start button text", "Leave it empty to show only the icon", t);
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *i = gtk_entry_new(), *br = gtk_button_new_with_label("Browse...");
  v = g_key_file_get_string(cfg_file, "bar", "start_icon", NULL);
  gtk_entry_set_text(GTK_ENTRY(i), v ? v : "");
  g_free(v);
  gtk_entry_set_placeholder_text(GTK_ENTRY(i), "No icon");
  gtk_entry_set_width_chars(GTK_ENTRY(i), 18);
  g_signal_connect(i, "changed", G_CALLBACK(on_start_icon), NULL);
  g_signal_connect(br, "clicked", G_CALLBACK(start_icon_browse), i);
  gtk_box_pack_start(GTK_BOX(h), i, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), br, FALSE, FALSE, 0);
  ui_row(b, "Start button icon", "A picture (SVG or PNG) or an icon name, like start-here", h);
}
/* barritas de RAM, CPU y red: el texto de al lado y el interruptor en el mismo renglon */
void on_entry_text(GtkEntry *e, Key *k) {
  g_key_file_set_string(cfg_file, k->group, k->key, gtk_entry_get_text(e));
  cfg_changed(k->apply);
}
